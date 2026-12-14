#include "session/network_setup.h"
#include "session/session_coordinator.h"
#include "video_surface.h"
#include <QApplication>
#include <QCommandLineParser>
#include <QCursor>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QScreen>
#include <QTimer>
#include <QWidget>

// Explicit manual test: captures the real desktop and clicks only this probe's window.
class InputTarget final : public QWidget
{
public:
    int moves = 0, presses = 0, releases = 0, keys = 0, scrolls = 0;
    QString typed;
    int animationFrame = 0;
protected:
    void mouseMoveEvent(QMouseEvent *) override { ++moves; }
    void mousePressEvent(QMouseEvent *) override { ++presses; update(); }
    void mouseReleaseEvent(QMouseEvent *) override { ++releases; update(); }
    void keyPressEvent(QKeyEvent *event) override { ++keys; typed += event->text(); update(); }
    void wheelEvent(QWheelEvent *) override { ++scrolls; update(); }
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), presses ? QColor("#16804a") : QColor("#245b96"));
        painter.fillRect((animationFrame * 7) % width(), 0, 24, height(), QColor("#d98426"));
        painter.setPen(Qt::white);
        painter.drawText(rect(), Qt::AlignCenter,
            QString("ZJdesk remote input test\npresses=%1 releases=%2 keys=%3 scrolls=%4")
                .arg(presses).arg(releases).arg(keys).arg(scrolls));
    }
};

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    QCommandLineParser parser;
    parser.addHelpOption();
    parser.addOptions({{"host", "Share desktop and accept input on the test window."},
        {"listen", "Start signaling service locally."},
        {"server", "Signaling URL.", "url"}, {"peer", "Other computer IPv4.", "ip"},
        {"output", "JSON lines report.", "path"},
        {"present", "Render received frames with the client OpenGL surface."},
        {"animate", "Animate the host test window at 30 FPS."},
        {"mobile-host", "Accept an Android probe, with explicit approval after a five-second check."},
        {"mobile-auto-approve", "Automatically approve paired Android requests."},
        {"media-only", "Skip the host test window and remote input."},
        {"seconds", "Test duration.", "seconds", "45"}});
    parser.process(app);
    bool durationValid = false;
    const int seconds = parser.value("seconds").toInt(&durationValid);
    if (!durationValid || seconds < 10 || seconds > 7200) return 2;
    QFile output(parser.value("output"));
    if (!output.open(QIODevice::WriteOnly | QIODevice::Truncate)) return 2;
    const auto record = [&](QJsonObject event) {
        event.insert("time", QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
        output.write(QJsonDocument(event).toJson(QJsonDocument::Compact) + '\n');
        output.flush();
    };
    const bool host = parser.isSet("host");
    const bool mobileHost = parser.isSet("mobile-host");
    const bool mobileAutoApprove = parser.isSet("mobile-auto-approve");
    const bool mediaOnly = parser.isSet("media-only");
    if (mobileHost && (!host || !parser.isSet("listen"))) return 2;
    if (mobileAutoApprove && !mobileHost) return 2;
    const bool present = !host && parser.isSet("present");
    VideoSurface surface;
    if (present)
    {
        surface.setWindowFlag(Qt::WindowStaysOnTopHint);
        surface.setAttribute(Qt::WA_ShowWithoutActivating);
        surface.resize(960, 540);
        surface.show();
    }
    const QUrl server(parser.value("server"));
    const auto savedCursor = QCursor::pos();
    InputTarget target;
    QTimer animation;
    QObject::connect(&animation, &QTimer::timeout, &target, [&] { ++target.animationFrame; target.update(); });
    if (host && !mediaOnly)
    {
        target.setWindowTitle("ZJdesk remote input test");
        target.setWindowFlag(Qt::WindowStaysOnTopHint);
        if (!mobileHost) target.setAttribute(Qt::WA_ShowWithoutActivating);
        target.setMouseTracking(true);
        target.resize(400, 240);
        target.move(QGuiApplication::primaryScreen()->geometry().center() - QPoint(200, 120));
        target.show();
        if (mobileHost) target.activateWindow();
        if (parser.isSet("animate")) animation.start(33);
    }
    bool dialed = false, sent = false;
    int frames = 0, accepted = 0;
    double maximumRttMs = 0;
    QElapsedTimer presentationClock;
    presentationClock.start();
    quint64 previousPresented = 0;
    zjdesk::NetworkSetup network;
    zjdesk::SessionCoordinator session;
    session.setRequiresMobileApproval(!mobileAutoApprove);
    QObject::connect(session.events(), &zjdesk::EventLog::appended, &app,
        [&](const QString &message) { record({{"event", "log"}, {"message", message}}); });
    QObject::connect(&network, &zjdesk::NetworkSetup::finished, &app, [&](bool ok, const QString &detail) {
        record({{"event", "network"}, {"ok", ok}, {"detail", detail}});
        if (!ok || !session.startRemoteAccess(server, host ? "ProbeHost" : "ProbeController", parser.value("peer")))
            app.exit(3);
    });
    QObject::connect(&session, &zjdesk::SessionCoordinator::stateChanged, &app,
        [&](zjdesk::SessionCoordinator::State state) {
            record({{"event", "state"}, {"state", int(state)}, {"detail", session.detail()}});
            if (mobileHost && state == zjdesk::SessionCoordinator::State::WaitingForPeer)
                record({{"event", "mobile-ready"}, {"code", session.remoteCode()}});
            if (!host && !dialed && state == zjdesk::SessionCoordinator::State::WaitingForPeer)
                dialed = session.connectRemoteIp();
        });
    QObject::connect(&session, &zjdesk::SessionCoordinator::remoteChanged, &app, [&] {
        record({{"event", "remote"}, {"state", int(session.remoteState())}, {"detail", session.remoteDetail()}});
        if (host && session.remoteState() == zjdesk::SessionCoordinator::RemoteState::Pending)
        {
            if (mobileAutoApprove)
            {
                record({{"event", "mobile-approval"}, {"gated", true}});
                app.exit(6);
                return;
            }
            if (mobileHost)
                QTimer::singleShot(5000, &app, [&] {
                    const bool gated = session.remoteState() == zjdesk::SessionCoordinator::RemoteState::Pending
                        && !session.screenActive() && target.presses == 0;
                    record({{"event", "mobile-approval"}, {"gated", gated}});
                    if (!gated || !session.grantControl()) app.exit(6);
                });
            else
                session.grantControl();
        }
    });
    QObject::connect(&session, &zjdesk::SessionCoordinator::shareFrame, &app,
        [&](const QImage &frame) {
            if (!frame.isNull()) ++frames;
            if (present) surface.setFrame(frame);
        });
    QObject::connect(&session, &zjdesk::SessionCoordinator::inputProbeAcknowledged, &app,
        [&](quint64 sequence, qint64 rtt, qint64 inject, bool ok) {
            if (ok) ++accepted;
            maximumRttMs = qMax(maximumRttMs, rtt / 1000.0);
            record({{"event", "ack"}, {"sequence", qint64(sequence)}, {"accepted", ok},
                {"rttMs", rtt / 1000.0}, {"injectUs", inject}});
        });
    QObject::connect(&session, &zjdesk::SessionCoordinator::shareStatisticsChanged, &app,
        [&](const zjdesk::ShareStats &stats) {
            const auto presented = surface.presentedFrames();
            const double presentedFps = 1000.0 * (presented - previousPresented)
                / qMax<qint64>(1, presentationClock.restart());
            previousPresented = presented;
            const double gapMaxMs = present ? surface.takePresentationGapMaxMs() : -1;
            const auto presentation = surface.presentationStatistics();
            if (present) session.reportSharePresentation(presented, true, gapMaxMs, presentation);
            record({{"event", "stats"}, {"frames", frames}, {"width", stats.size.width()},
                {"presentedFps", present ? presentedFps : -1},
                {"presentationGapMaxMs", gapMaxMs}, {"presentation", presentation.toJson()},
                {"intervalSeconds", stats.intervalSeconds},
                {"height", stats.size.height()}, {"fps", stats.deliveredFps}, {"targetFps", stats.targetFps},
                {"mbps", stats.networkMbps}, {"codec", stats.codec}, {"transport", stats.transport},
                {"keyframes", qint64(stats.keyframes)}, {"maxKeyframeBytes", qint64(stats.maxKeyframeBytes)},
                {"maxEncodedFrameBytes", qint64(stats.maxEncodedFrameBytes)},
                {"processedFps", stats.processedFps}, {"packetsLost", stats.packetsLost},
                {"jitterMs", stats.jitterMs}, {"controlRttMs", stats.controlRttMs},
                {"transportExcessMs", stats.transportExcessMs}, {"peerFps", stats.peerFps},
                {"minimized", surface.isMinimized()}, {"diagnostics", stats.timingDiagnostics()},
                {"local", stats.localAddress}, {"remote", stats.remoteAddress},
                {"maximumBitrate", stats.congestionMaximumBitrate}, {"encoderBitrate", stats.encoderBitrate}});
            if (host || mediaOnly || sent || frames < 10
                || session.remoteState() != zjdesk::SessionCoordinator::RemoteState::Controlling) return;
            sent = true;
            session.sendRemoteInput({{"kind", "move"}, {"x", 0.5}, {"y", 0.5}, {"probe", true}});
            QTimer::singleShot(400, &app, [&] {
                session.sendRemoteInput({{"kind", "button"}, {"button", 1}, {"pressed", true}, {"x", 0.5}, {"y", 0.5}});
            });
            QTimer::singleShot(600, &app, [&] {
                session.sendRemoteInput({{"kind", "button"}, {"button", 1}, {"pressed", false}, {"x", 0.5}, {"y", 0.5}});
            });
        });
    QTimer::singleShot(seconds * 1000, Qt::PreciseTimer, &app, [&] {
        const bool ok = mediaOnly ? frames >= 30
            : host ? target.moves > 0 && target.presses >= 1 && target.releases == target.presses
                       && (mobileHost || target.presses == 1)
                             : frames >= 30 && accepted == 3;
        record({{"event", "result"}, {"ok", ok}, {"frames", frames}, {"accepted", accepted},
            {"moves", target.moves}, {"presses", target.presses}, {"releases", target.releases},
            {"keys", target.keys}, {"typed", target.typed}, {"scrolls", target.scrolls}, {"maximumRttMs", maximumRttMs}});
        session.leave();
        app.exit(ok ? 0 : 4);
    });
    QTimer::singleShot(0, &app, [&] {
        if (parser.isSet("listen") && !network.startLocalServer(quint16(server.port(8765))))
            return app.exit(5);
        if (mobileHost)
        {
            if (!session.startRemoteAccess(server, "ProbeHost", {}, true)) app.exit(3);
            return;
        }
        network.verifyPeer(parser.value("peer"), server);
    });
    const int result = app.exec();
    if (host && !mediaOnly) QCursor::setPos(savedCursor);
    return result;
}
