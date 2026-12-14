#include "session/session_coordinator.h"
#include "signaling/room_server.h"
#include "media/share_quality.h"
#include "media/test_frame_marker.h"
#include "session/network_setup.h"
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QThread>
#include <QScopeGuard>
#include <QtTest>
#include <algorithm>

using Preview = zjdesk::SessionCoordinator::PreviewState;

class MediaTests : public QObject
{
    Q_OBJECT
private slots:
    void latencyMarkerCrossesVp9AndReportsReceiverLatency_data()
    {
        QTest::addColumn<bool>("immediate");
        QTest::addColumn<bool>("wideArea");
        QTest::newRow("scheduled") << false << true;
        QTest::newRow("immediate") << true << true;
        QTest::newRow("lan-immediate") << true << false;
    }

    void latencyMarkerCrossesVp9AndReportsReceiverLatency()
    {
        QFETCH(bool, immediate);
        QFETCH(bool, wideArea);
        QVERIFY(zjdesk::MediaEnvironment::inspect().ready);
        const QList<QByteArray> variables{
            "ZJDESK_WEBRTC_LATENCY_MS", "ZJDESK_SHARE_WAN", "ZJDESK_SHARE_LOW_BANDWIDTH"};
        QList<QByteArray> original;
        for (const auto &name : variables) original.append(qgetenv(name.constData()));
        const auto restore = qScopeGuard([&] {
            for (qsizetype i = 0; i < variables.size(); ++i)
                if (original.at(i).isNull()) qunsetenv(variables.at(i).constData());
                else qputenv(variables.at(i).constData(), original.at(i));
        });
        qputenv("ZJDESK_WEBRTC_LATENCY_MS", "150");
        qputenv("ZJDESK_SHARE_WAN", wideArea ? "1" : "0");
        qputenv("ZJDESK_SHARE_LOW_BANDWIDTH", "0");
        using Playback = zjdesk::ScreenShare::Playback;
        zjdesk::ScreenShare sender;
        zjdesk::ScreenShare receiver(nullptr, immediate ? Playback::Immediate : Playback::Scheduled);
        QImage received;
        zjdesk::ShareStats stats;
        QObject callbacks;
        bool stopped = false;
        connect(&sender, &zjdesk::ScreenShare::negotiationReady, &receiver,
            [&](quint64 epoch, const QString &type, const QJsonObject &payload) { receiver.negotiate(type, payload, epoch); });
        connect(&receiver, &zjdesk::ScreenShare::negotiationReady, &sender,
            [&](quint64 epoch, const QString &type, const QJsonObject &payload) { sender.negotiate(type, payload, epoch); });
        connect(&receiver, &zjdesk::ScreenShare::controlChannelChanged, &callbacks, [&](quint64 epoch, bool ready) {
            if (ready) receiver.sendControl({{"_zjdeskLatencyMarker", true}, {"epoch", "123"}, {"sequence", "456"}}, epoch);
        });
        connect(&receiver, &zjdesk::ScreenShare::frameReady, &callbacks, [&](quint64, const QImage &frame) {
            const auto marker = zjdesk::TestFrameMarker::read(frame);
            if (received.isNull() && marker && marker->epoch == 123 && marker->sequence == 456)
                received = frame;
        });
        connect(&receiver, &zjdesk::ScreenShare::statisticsReady, &callbacks,
            [&](quint64, const zjdesk::ShareStats &value) { stats = value; });
        connect(&receiver, &zjdesk::ScreenShare::statusChanged, &callbacks,
            [&](quint64 epoch, const QString &state, const QString &) { stopped |= epoch == 18 && state == "stopped"; });
        receiver.start(false, "test-latency", 17, 30, 30);
        sender.start(true, "test-latency", 17, 30, 30);
        QTRY_VERIFY_WITH_TIMEOUT(!received.isNull(), 15000);
        QTRY_VERIFY_WITH_TIMEOUT(stats.pullPlayoutSamples > 0, 5000);
        QCOMPARE(stats.requestedLatencyMs, 150);
        QCOMPARE(stats.actualLatencyMs, 150);
        QCOMPARE(stats.sinkSync, wideArea && !immediate);
        QVERIFY(!stats.jitterBufferLatenciesMs.isEmpty());
        for (const auto value : stats.jitterBufferLatenciesMs) QCOMPARE(value.toInt(), 150);
        sender.stop(18);
        receiver.stop(18);
        QTRY_VERIFY(stopped);
        // A retained frame must survive the pipeline releasing its own reference.
        const auto retained = zjdesk::TestFrameMarker::read(received);
        QVERIFY(retained);
        QCOMPARE(retained->epoch, quint32(123));
        QCOMPARE(retained->sequence, quint32(456));
    }

    void directWanShareDeliversFramesWithoutPlaybackWait()
    {
        const auto wan = qgetenv("ZJDESK_SHARE_WAN");
        const auto conservative = qgetenv("ZJDESK_SHARE_LOW_BANDWIDTH");
        const auto restore = qScopeGuard([&] {
            if (wan.isNull()) qunsetenv("ZJDESK_SHARE_WAN");
            else qputenv("ZJDESK_SHARE_WAN", wan);
            if (conservative.isNull()) qunsetenv("ZJDESK_SHARE_LOW_BANDWIDTH");
            else qputenv("ZJDESK_SHARE_LOW_BANDWIDTH", conservative);
        });
        qputenv("ZJDESK_SHARE_WAN", "1");
        qputenv("ZJDESK_SHARE_LOW_BANDWIDTH", "0");
        zjdesk::RoomServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const QUrl url(QString("ws://127.0.0.1:%1").arg(server.port()));
        zjdesk::SessionCoordinator sender, receiver;
        QVERIFY(sender.join(url, "wan-share", "Sender"));
        QVERIFY(receiver.join(url, "wan-share", "Receiver"));
        QTRY_COMPARE(sender.memberCount(), 2);
        QVERIFY(sender.startScreenShare("test-hd"));
        QTRY_VERIFY_WITH_TIMEOUT(receiver.shareStats().pullPlayoutSamples > 0, 15000);
        const auto stats = receiver.shareStats();
        QVERIFY(!stats.sinkSync);
        QCOMPARE(stats.actualLatencyMs, stats.requestedLatencyMs);
        QVERIFY(!stats.jitterBufferLatenciesMs.isEmpty());
        for (const auto value : stats.jitterBufferLatenciesMs)
            QCOMPARE(value.toInt(), stats.requestedLatencyMs);
    }

    void conferenceUsesSelectedLocalAddress()
    {
        QVERIFY(zjdesk::MediaEnvironment::inspect().ready);
        const auto addresses = zjdesk::NetworkSetup::localAddresses();
        if (addresses.isEmpty()) QSKIP("No active IPv4 interface");
        const auto original = qgetenv("ZJDESK_WEBRTC_LOCAL_ADDRESS");
        const auto restore = qScopeGuard([original] {
            if (original.isNull()) qunsetenv("ZJDESK_WEBRTC_LOCAL_ADDRESS");
            else qputenv("ZJDESK_WEBRTC_LOCAL_ADDRESS", original);
        });
        qputenv("ZJDESK_WEBRTC_LOCAL_ADDRESS", addresses.first().toUtf8());
        zjdesk::ConferenceMedia media;
        QStringList candidates;
        connect(&media, &zjdesk::ConferenceMedia::negotiationReady, &media,
            [&](quint64, const QString &type, const QJsonObject &payload) {
                if (type == "ice") candidates.append(payload.value("candidate").toString());
            });
        media.start(true, {"test", "test", "test"}, 1);
        QTRY_VERIFY_WITH_TIMEOUT(!candidates.isEmpty(), 10000);
        QTest::qWait(300);
        for (const auto &candidate : candidates)
            QCOMPARE(candidate.split(' ').value(4), addresses.first());
        media.stop(2);
    }

    void conferenceRejectsUnavailableLocalAddress()
    {
        QVERIFY(zjdesk::MediaEnvironment::inspect().ready);
        const auto original = qgetenv("ZJDESK_WEBRTC_LOCAL_ADDRESS");
        const auto restore = qScopeGuard([original] {
            if (original.isNull()) qunsetenv("ZJDESK_WEBRTC_LOCAL_ADDRESS");
            else qputenv("ZJDESK_WEBRTC_LOCAL_ADDRESS", original);
        });
        qputenv("ZJDESK_WEBRTC_LOCAL_ADDRESS", "invalid-address");
        zjdesk::ConferenceMedia media;
        QSignalSpy states(&media, &zjdesk::ConferenceMedia::statusChanged);
        media.start(true, {"test", "test", "test"}, 1);
        QTRY_VERIFY(!states.isEmpty());
        QCOMPARE(states.first().at(1).toString(), QString("failed"));
        QVERIFY(states.first().at(2).toString().contains(QStringLiteral("本地地址")));
    }

    void meetingAdaptsToSlowFrameConsumer()
    {
        QVERIFY(zjdesk::MediaEnvironment::inspect().ready);
        int running = 0;
        QImage local;
        zjdesk::MeetingMedia a, b;
        QSignalSpy readyA(&a, &zjdesk::MeetingMedia::statusChanged);
        QSignalSpy readyB(&b, &zjdesk::MeetingMedia::statusChanged);
        connect(&a, &zjdesk::MeetingMedia::peerStatusChanged, &a,
            [&](quint64, const QString &, const QString &status) { if (status == "running") ++running; });
        connect(&a, &zjdesk::MeetingMedia::localFrame, &a,
            [&](quint64, const QImage &image) { local = image; });
        connect(&a, &zjdesk::MeetingMedia::negotiationReady, &b,
            [&](quint64 epoch, const QString &, const QString &type, const QJsonObject &payload) {
                b.negotiate("a", type, payload, epoch);
            });
        connect(&b, &zjdesk::MeetingMedia::negotiationReady, &a,
            [&](quint64 epoch, const QString &, const QString &type, const QJsonObject &payload) {
                a.negotiate("b", type, payload, epoch);
            });
        a.start({"test", "test", "test"}, 1);
        b.start({"test", "test", "test"}, 1);
        QTRY_VERIFY(!readyA.isEmpty() && !readyB.isEmpty());
        QCOMPARE(readyA.first().at(1).toString(), QString("ready"));
        QCOMPARE(readyB.first().at(1).toString(), QString("ready"));
        b.addPeer("a", false, 1);
        a.addPeer("b", true, 1);
        QTRY_VERIFY_WITH_TIMEOUT(running > 0 && !local.isNull(), 15000);
        QTest::qWait(1500);
        const auto before = running;
        // Keep encoding alive while the UI cannot consume shared capture frames.
        QThread::msleep(3500);
        QTRY_VERIFY_WITH_TIMEOUT(running > before, 5000);
        QCOMPARE(local.size(), QSize(640, 480));
        a.stop(2); b.stop(2);
    }

    void conferenceFourMembersLeaveAndRejoin()
    {
        using Session = zjdesk::SessionCoordinator;
        zjdesk::RoomServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const QUrl url(QString("ws://127.0.0.1:%1").arg(server.port()));
        QMap<QString, quint64> frames[4], audio[4];
        QMap<QString, double> peaks[4];
        double mixed[4] = {};
        Session a, b, c, d;
        Session *sessions[] = {&a, &b, &c, &d};
        for (int i = 0; i < 4; ++i)
        {
            auto *session = sessions[i];
            session->setConferenceAutoConnect(true);
            QVERIFY(session->setConferenceDevices({"test", "test", "test"}));
            connect(session, &Session::conferencePeerFrame, this, [&, i](const QString &id, const QImage &image) {
                if (!image.isNull()) ++frames[i][id];
            });
            connect(session, &Session::conferencePeerAudioReceived, this,
                [&, i](const QString &id, quint64 count, double peak) { audio[i][id] = count; peaks[i][id] = peak; });
            connect(session, &Session::conferenceAudioReceived, this, [&, i](quint64, double peak) { mixed[i] = peak; });
            QVERIFY(session->join(url, "four-media", QString::number(i), Session::RoomType::Meeting));
            if (i == 0) continue;
            for (int j = 0; j <= i; ++j)
            {
                QTRY_COMPARE_WITH_TIMEOUT(sessions[j]->conferencePeerStatus().values().count("running"), i, 15000);
                QTRY_VERIFY_WITH_TIMEOUT(frames[j].size() == i && audio[j].size() == i, 10000);
                QTRY_VERIFY(mixed[j] > 0.01);
            }
        }
        for (int i = 0; i < 4; ++i)
            for (const auto &id : sessions[i]->conferencePeers().keys())
            {
                QVERIFY(frames[i].value(id) > 0);
                QVERIFY(audio[i].value(id) > 0);
                QTRY_VERIFY(peaks[i].value(id) > 0.01);
            }
        // Muting one source must leave the other two sources audible.
        a.setConferenceMuted(true, true, false);
        for (int i = 1; i < 4; ++i)
        {
            const auto id = sessions[i]->conferencePeers().key("0");
            QTRY_VERIFY(sessions[i]->conferencePeerCameraHidden(id));
            QTRY_VERIFY(peaks[i].value(id) < 0.0001);
            QTRY_VERIFY(mixed[i] > 0.01);
        }
        b.setConferenceMuted(false, false, true);
        QTRY_VERIFY(mixed[1] < 0.0001);
        b.setConferenceMuted(false, false, false);
        a.setConferenceMuted(false, false, false);
        QTRY_VERIFY(mixed[1] > 0.01);
        // Each of the receiver's three mixer inputs must reach its output.
        for (int i = 0; i < 3; ++i) sessions[i]->setConferenceMuted(true, false, false);
        QTRY_VERIFY(mixed[3] < 0.0001);
        for (int i = 0; i < 3; ++i)
        {
            sessions[i]->setConferenceMuted(false, false, false);
            QTRY_VERIFY(mixed[3] > 0.01);
            sessions[i]->setConferenceMuted(true, false, false);
            QTRY_VERIFY(mixed[3] < 0.0001);
        }
        for (int i = 0; i < 3; ++i) sessions[i]->setConferenceMuted(false, false, false);
        QTRY_VERIFY(mixed[3] > 0.01);
        c.leave();
        for (const int i : {0, 1, 3})
        {
            QTRY_COMPARE(sessions[i]->memberCount(), 3);
            QTRY_COMPARE(sessions[i]->conferencePeerStatus().values().count("running"), 2);
            const auto before = frames[i];
            for (const auto &id : sessions[i]->conferencePeers().keys())
                QTRY_VERIFY(frames[i].value(id) > before.value(id) + 3);
            QTRY_VERIFY(mixed[i] > 0.01);
        }
        QTRY_VERIFY(!c.conferenceDevicesBusy());
        QVERIFY(c.join(url, "four-media", "2", Session::RoomType::Meeting));
        for (int i = 0; i < 4; ++i)
        {
            QTRY_COMPARE(sessions[i]->conferencePeerStatus().values().count("running"), 3);
            const auto before = frames[i];
            for (const auto &id : sessions[i]->conferencePeers().keys())
                QTRY_VERIFY(frames[i].value(id) > before.value(id) + 3);
        }
        for (auto *session : sessions) session->leave();
        for (auto *session : sessions) QTRY_VERIFY(!session->conferenceDevicesBusy());
    }

    void linuxControlsWindowsWithoutDesktopInput()
    {
#ifndef Q_OS_LINUX
        QSKIP("Linux cross-machine controller only");
#else
        if (qEnvironmentVariable("ZJDESK_WINDOWS_CONTROL_RECEIVER") != "1")
            QSKIP("Explicit cross-machine backend validation only");
        using Remote = zjdesk::SessionCoordinator::RemoteState;
        zjdesk::SessionCoordinator controller;
        quint64 frames = 0;
        zjdesk::RemoteCursor cursor;
        connect(&controller, &zjdesk::SessionCoordinator::remoteCursorChanged, this,
            [&](const zjdesk::RemoteCursor &value) { cursor = value; });
        connect(&controller, &zjdesk::SessionCoordinator::shareFrame, this, [&](const QImage &) { ++frames; });
        QSignalSpy probes(&controller, &zjdesk::SessionCoordinator::inputProbeAcknowledged);
        QVERIFY(controller.join(QUrl(qEnvironmentVariable("ZJDESK_TEST_SERVER")), "windows-host-test", "Linux"));
        QTRY_VERIFY_WITH_TIMEOUT(controller.canRequestControl(), 60000);
        QVERIFY(controller.requestControl());
        QTRY_COMPARE_WITH_TIMEOUT(controller.remoteState(), Remote::Idle, 15000);
        QVERIFY(!controller.screenActive());
        QVERIFY(controller.requestControl());
        QTRY_COMPARE_WITH_TIMEOUT(controller.remoteState(), Remote::Controlling, 45000);
        QTRY_VERIFY_WITH_TIMEOUT(controller.shareStats().processedFps > 0, 15000);
        QTRY_VERIFY_WITH_TIMEOUT(cursor.visible && !cursor.image.isNull(), 10000);
        QVERIFY(cursor.image.rect().contains(cursor.hotspot));
        QVERIFY(!cursor.screenSize.isEmpty());
        qInfo() << "Windows cursor shape received on Linux:" << cursor.image.size() << cursor.hotspot;
        controller.sendRemoteInput({{"kind", "unsupported-test-event"}, {"probe", true}});
        QTRY_COMPARE_WITH_TIMEOUT(probes.size(), 1, 10000);
        QCOMPARE(probes.first().at(3).toBool(), false);
        QList<qint64> probeTimes;
        // Exercise the real input queue under desktop capture without moving
        // the pointer or injecting a native button/key event.
        for (int sample = 0; sample < 200; ++sample)
        {
            const auto count = probes.size();
            controller.sendRemoteInput({{"kind", "unsupported-test-event"}, {"probe", true}});
            QVERIFY(probes.size() > count || probes.wait(10000));
            QCOMPARE(probes.size(), count + 1);
            QCOMPARE(probes.last().at(3).toBool(), false);
            probeTimes.append(probes.last().at(1).toLongLong());
        }
        std::sort(probeTimes.begin(), probeTimes.end());
        qInfo() << "No-op input RTT us p50/p95/p99/max:"
            << probeTimes.at(100) << probeTimes.at(190) << probeTimes.at(198) << probeTimes.last();
        if (qEnvironmentVariable("ZJDESK_WINDOWS_CLICK_ACCEPTANCE") == "1")
        {
            // Explicitly enabled with the dedicated Windows test button visible.
            for (int click = 0; click < 20; ++click)
            {
                for (const bool pressed : {true, false})
                {
                    const auto count = probes.size();
                    controller.sendRemoteInput({{"kind", "button"}, {"button", int(Qt::LeftButton)},
                        {"pressed", pressed}, {"x", 0.5}, {"y", 0.5}, {"probe", true}});
                    QVERIFY(probes.size() > count || probes.wait(10000));
                    QCOMPARE(probes.size(), count + 1);
                    QCOMPARE(probes.last().at(3).toBool(), true);
                }
                QTest::qWait(100);
            }
        }
        const auto first = frames;
        QTest::qWait(10000);
        const auto stats = controller.shareStats();
        QVERIFY(stats.targetFps > 0 && stats.targetFps <= 60);
        QVERIFY(stats.processedFps > 0);
        QVERIFY(stats.deliveredFps > 0);
        QVERIFY(frames > first);
        QCOMPARE(stats.decoder, QString("vp9dec"));
        qInfo().noquote() << "Real Windows desktop -> Linux backend (no presentation/input acceptance):"
            << QJsonDocument(QJsonObject{{"width", stats.size.width()}, {"height", stats.size.height()},
                {"targetFps", stats.targetFps}, {"decodedFps", stats.processedFps},
                {"deliveredFps", stats.deliveredFps}, {"transport", stats.transport},
                {"packetsLost", stats.packetsLost}, {"codec", stats.codec},
                {"probeRoundTripUs", probes.first().at(1).toLongLong()}}).toJson(QJsonDocument::Compact);
        controller.stopControl();
        QTRY_COMPARE_WITH_TIMEOUT(controller.shareState(), Preview::Stopped, 10000);
        controller.leave();
#endif
    }

    void screenShareNegotiatesReceiverDisplayLimit()
    {
        QVERIFY(zjdesk::MediaEnvironment::inspect().ready);
        zjdesk::RoomServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const QUrl url(QString("ws://127.0.0.1:%1").arg(server.port()));
        zjdesk::SessionCoordinator sender;
        zjdesk::SignalingClient peer;
        QSignalSpy connected(&peer, &zjdesk::SignalingClient::connected);
        QList<int> targets;
        connect(&peer, &zjdesk::SignalingClient::messageReceived, this, [&](const zjdesk::protocol::Message &message) {
            if (message.type == "share" && message.payload.value("action") == "profile")
                targets.append(message.payload.value("fps").toInt());
        });
        QVERIFY(sender.join(url, "display-limit", "Host"));
        QTRY_COMPARE(sender.state(), zjdesk::SessionCoordinator::State::WaitingForPeer);
        peer.open(url);
        QTRY_COMPARE(connected.count(), 1);
        QVERIFY(peer.send({"join", {{"roomId", "display-limit"}, {"name", "Controller"}}}));
        QTRY_COMPARE(sender.state(), zjdesk::SessionCoordinator::State::PeerAvailable);
        // remoteChanged confirms the receiver capabilities have been consumed.
        QSignalSpy remote(&sender, &zjdesk::SessionCoordinator::remoteChanged);
        QVERIFY(peer.send({"control", {{"action", "capabilities"}, {"control", false}, {"maximumFps", 30}}}));
        QTRY_VERIFY(!remote.isEmpty());
        QVERIFY(sender.startScreenShare("test"));
        QTRY_VERIFY_WITH_TIMEOUT(!targets.isEmpty(), 10000);
        QCOMPARE(targets.last(), 30);
        sender.stopScreenShare();
        QTRY_COMPARE(sender.shareState(), Preview::Stopped);
        peer.close();
        QTRY_COMPARE(sender.state(), zjdesk::SessionCoordinator::State::WaitingForPeer);
        targets.clear();
        peer.open(url);
        QTRY_COMPARE(connected.count(), 2);
        QVERIFY(peer.send({"join", {{"roomId", "display-limit"}, {"name", "Legacy controller"}}}));
        QTRY_COMPARE(sender.state(), zjdesk::SessionCoordinator::State::PeerAvailable);
        QVERIFY(sender.startScreenShare("test"));
        QTRY_VERIFY_WITH_TIMEOUT(!targets.isEmpty(), 10000);
        QCOMPARE(targets.last(), 60); // A departed peer must not leave its limit behind.
        sender.leave();
    }

    void conferenceJoinDefaults_data()
    {
        QTest::addColumn<bool>("microphone");
        QTest::addColumn<bool>("camera");
        QTest::addColumn<bool>("speaker");
        QTest::newRow("microphone-off") << false << true << true;
        QTest::newRow("camera-off") << true << false << true;
        QTest::newRow("speaker-off") << true << true << false;
        QTest::newRow("all-off") << false << false << false;
    }

    void conferenceJoinDefaults()
    {
        QFETCH(bool, microphone);
        QFETCH(bool, camera);
        QFETCH(bool, speaker);
        using CS = zjdesk::SessionCoordinator::ConferenceState;
        zjdesk::RoomServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const QUrl url(QString("ws://127.0.0.1:%1").arg(server.port()));
        zjdesk::SessionCoordinator alice, bob;
        if (!alice.mediaEnvironment().ready) QSKIP("GStreamer is not enabled in this build");
        for (auto *session : {&alice, &bob})
        {
            session->setConferenceAutoConnect(true);
            QVERIFY(session->setConferenceDevices({"test", "test", "test"}));
        }
        alice.setConferenceJoinDefaults(microphone, camera, speaker);
        QSignalSpy frames(&bob, &zjdesk::SessionCoordinator::conferenceRemoteFrame);
        QSignalSpy aa(&alice, &zjdesk::SessionCoordinator::conferenceAudioReceived);
        QSignalSpy ba(&bob, &zjdesk::SessionCoordinator::conferenceAudioReceived);
        QVERIFY(alice.join(url, "join-defaults", "Alice", zjdesk::SessionCoordinator::RoomType::Meeting));
        QVERIFY(bob.join(url, "join-defaults", "Bob", zjdesk::SessionCoordinator::RoomType::Meeting));
        QTRY_COMPARE_WITH_TIMEOUT(alice.conferenceState(), CS::Running, 15000);
        QTRY_COMPARE_WITH_TIMEOUT(bob.conferenceState(), CS::Running, 15000);
        QCOMPARE(alice.conferenceMicrophoneMuted(), !microphone);
        QCOMPARE(alice.conferenceCameraHidden(), !camera);
        QCOMPARE(alice.conferenceSpeakerMuted(), !speaker);
        QTRY_COMPARE(bob.conferenceRemoteCameraHidden(), !camera);
        QTRY_VERIFY(!frames.isEmpty() && !aa.isEmpty() && !ba.isEmpty());
        // Verify the actual media, not just the coordinator flags.
        QTRY_COMPARE(ba.last().at(1).toDouble() > 0.01, microphone);
        QTRY_COMPARE(aa.last().at(1).toDouble() > 0.01, speaker);
        QTRY_COMPARE(qvariant_cast<QImage>(frames.last().at(0)).pixelColor(320, 240).lightness() >= 8, camera);
        if (!camera)
            for (const auto &frame : frames)
                QVERIFY(qvariant_cast<QImage>(frame.at(0)).pixelColor(320, 240).lightness() < 8);
        // Updating future defaults must leave the active call unchanged.
        alice.setConferenceJoinDefaults(!microphone, !camera, !speaker);
        QCOMPARE(alice.conferenceMicrophoneMuted(), !microphone);
        QCOMPARE(alice.conferenceCameraHidden(), !camera);
        QCOMPARE(alice.conferenceSpeakerMuted(), !speaker);
        alice.setConferenceMuted(false, false, false);
        QTRY_VERIFY(ba.last().at(1).toDouble() > 0.01 && aa.last().at(1).toDouble() > 0.01);
        QTRY_VERIFY(!bob.conferenceRemoteCameraHidden());
        alice.leave(); bob.leave();
    }

    void conferenceAutoConnectsOnJoinAndRejoin()
    {
        using CS = zjdesk::SessionCoordinator::ConferenceState;
        zjdesk::RoomServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const QUrl url(QString("ws://127.0.0.1:%1").arg(server.port()));
        zjdesk::SessionCoordinator alice, bob;
        if (!alice.mediaEnvironment().ready) QSKIP("GStreamer is not enabled in this build");
        alice.setConferenceAutoConnect(true);
        bob.setConferenceAutoConnect(true);
        QVERIFY(alice.setConferenceDevices({"test", "test", "test"}));
        QVERIFY(bob.setConferenceDevices({"test", "test", "test"}));
        QSignalSpy af(&alice, &zjdesk::SessionCoordinator::conferenceRemoteFrame);
        QSignalSpy bf(&bob, &zjdesk::SessionCoordinator::conferenceRemoteFrame);
        QSignalSpy audio(&bob, &zjdesk::SessionCoordinator::conferenceAudioReceived);
        // Assistance membership must never start camera or microphone capture.
        QVERIFY(alice.join(url, "auto-conference", "Alice"));
        QVERIFY(bob.join(url, "auto-conference", "Bob"));
        QTRY_COMPARE(alice.memberCount(), 2);
        QTRY_COMPARE(bob.memberCount(), 2);
        QCOMPARE(alice.conferenceState(), CS::Idle);
        QCOMPARE(bob.conferenceState(), CS::Idle);
        alice.leave(); bob.leave();
        for (int cycle = 0; cycle < 2; ++cycle)
        {
            af.clear(); bf.clear(); audio.clear();
            auto &first = cycle == 0 ? alice : bob;
            auto &second = cycle == 0 ? bob : alice;
            QVERIFY(first.join(url, "auto-conference", "First", zjdesk::SessionCoordinator::RoomType::Meeting));
            QTRY_COMPARE(first.memberCount(), 1);
            QCOMPARE(first.conferenceState(), CS::Idle);
            QVERIFY(second.join(url, "auto-conference", "Second", zjdesk::SessionCoordinator::RoomType::Meeting));
            QTRY_COMPARE_WITH_TIMEOUT(alice.conferenceState(), CS::Running, 15000);
            QTRY_COMPARE_WITH_TIMEOUT(bob.conferenceState(), CS::Running, 15000);
            QTRY_VERIFY(!af.isEmpty() && !bf.isEmpty() && !audio.isEmpty());
            QTRY_VERIFY(audio.last().at(1).toDouble() > 0.01);
            second.leave();
            QTRY_COMPARE(first.memberCount(), 1);
            QTRY_COMPARE(first.conferenceState(), CS::Idle);
            QTRY_VERIFY(!first.conferenceDevicesBusy() && !second.conferenceDevicesBusy());
            first.leave();
        }
        // A failed device must report failure once, without automatically reopening it.
        QVERIFY(alice.setConferenceDevices({"missing-camera-for-regression", "test", "test"}));
        QVERIFY(alice.join(url, "auto-conference", "Alice", zjdesk::SessionCoordinator::RoomType::Meeting));
        QVERIFY(bob.join(url, "auto-conference", "Bob", zjdesk::SessionCoordinator::RoomType::Meeting));
        QTRY_COMPARE_WITH_TIMEOUT(alice.conferenceState(), CS::Failed, 15000);
        QTRY_COMPARE(bob.conferenceState(), CS::Idle);
        QTest::qWait(200);
        QCOMPARE(alice.conferenceState(), CS::Failed);
        QCOMPARE(alice.memberCount(), 2);
        alice.leave(); bob.leave();
    }

    void conferenceCarriesBidirectionalVideoAndAudio()
    {
        using CS = zjdesk::SessionCoordinator::ConferenceState;
        zjdesk::RoomServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const QUrl url(QString("ws://127.0.0.1:%1").arg(server.port()));
        zjdesk::SessionCoordinator alice, bob;
        QVERIFY(alice.setConferenceDevices({"test", "test", "test"}));
        QVERIFY(bob.setConferenceDevices({"test", "test", "test"}));
        QSignalSpy af(&alice, &zjdesk::SessionCoordinator::conferenceRemoteFrame);
        QSignalSpy bf(&bob, &zjdesk::SessionCoordinator::conferenceRemoteFrame);
        QSignalSpy aa(&alice, &zjdesk::SessionCoordinator::conferenceAudioReceived);
        QSignalSpy ba(&bob, &zjdesk::SessionCoordinator::conferenceAudioReceived);
        QVERIFY(alice.join(url, "conference-media", "Alice", zjdesk::SessionCoordinator::RoomType::Meeting));
        QVERIFY(bob.join(url, "conference-media", "Bob", zjdesk::SessionCoordinator::RoomType::Meeting));
        QTRY_COMPARE(alice.memberCount(), 2);
        QTRY_COMPARE(bob.memberCount(), 2);
        QVERIFY(alice.startPreview("test"));
        QVERIFY(alice.startAudioTest(false));
        QTRY_COMPARE(alice.previewState(), Preview::Running);
        QTRY_COMPARE(alice.audioState(), Preview::Running);
        for (int cycle = 0; cycle < 2; ++cycle)
        {
            af.clear(); bf.clear(); aa.clear(); ba.clear();
            QVERIFY(alice.startConference());
            QTRY_COMPARE(bob.conferenceState(), CS::Incoming);
            QVERIFY(af.isEmpty()); QVERIFY(bf.isEmpty());
            QVERIFY(aa.isEmpty()); QVERIFY(ba.isEmpty());
            QVERIFY(bob.acceptConference());
            QTRY_VERIFY_WITH_TIMEOUT(alice.conferenceState() != CS::Connecting && alice.conferenceState() != CS::Calling, 15000);
            QVERIFY2(alice.conferenceState() == CS::Running, qPrintable(alice.conferenceDetail() + "; " + bob.conferenceDetail()));
            QTRY_VERIFY_WITH_TIMEOUT(bob.conferenceState() == CS::Running || bob.conferenceState() == CS::Failed, 15000);
            QVERIFY2(bob.conferenceState() == CS::Running, qPrintable(bob.conferenceDetail()));
            QTRY_VERIFY(!af.isEmpty() && !bf.isEmpty() && !aa.isEmpty() && !ba.isEmpty());
            QVERIFY(!qvariant_cast<QImage>(af.last().at(0)).isNull());
            QVERIFY(!qvariant_cast<QImage>(bf.last().at(0)).isNull());
            QVERIFY(aa.last().at(1).toDouble() > 0.01);
            QVERIFY(ba.last().at(1).toDouble() > 0.01);
            QCOMPARE(alice.previewState(), Preview::Stopped);
            QCOMPARE(alice.audioState(), Preview::Stopped);
            QVERIFY(!alice.startPreview("test"));
            QVERIFY(!alice.startAudioTest(false));
            alice.setConferenceMuted(true, true, false);
            QTRY_VERIFY_WITH_TIMEOUT(ba.last().at(1).toDouble() < 0.0001, 5000);
            QTRY_VERIFY_WITH_TIMEOUT(qvariant_cast<QImage>(bf.last().at(0)).pixelColor(320, 240).lightness() < 8, 5000);
            alice.setConferenceMuted(false, false, false);
            QTRY_VERIFY_WITH_TIMEOUT(ba.last().at(1).toDouble() > 0.01, 5000);
            alice.setConferenceMuted(false, false, true);
            QTRY_VERIFY_WITH_TIMEOUT(aa.last().at(1).toDouble() < 0.0001, 5000);
            QVERIFY(ba.last().at(1).toDouble() > 0.01);
            alice.setConferenceMuted(false, false, false);
            QTRY_VERIFY_WITH_TIMEOUT(aa.last().at(1).toDouble() > 0.01, 5000);
            if (cycle == 0)
            {
                QVERIFY(alice.startScreenShare("test", 15));
                QTRY_COMPARE_WITH_TIMEOUT(bob.shareState(), Preview::Running, 15000);
                alice.stopScreenShare();
                QTRY_COMPARE(bob.shareState(), Preview::Stopped);
                QCOMPARE(alice.conferenceState(), CS::Running);
                QCOMPARE(bob.conferenceState(), CS::Running);
            }
            if (cycle == 0) bob.stopConference();
            else bob.leave();
            QTRY_COMPARE(alice.conferenceState(), CS::Idle);
            QCOMPARE(bob.conferenceState(), CS::Idle);
            QTRY_VERIFY(!alice.conferenceDevicesBusy() && !bob.conferenceDevicesBusy());
            QTRY_COMPARE(alice.memberCount(), cycle == 0 ? 2 : 1);
        }
    }

    void conferenceRejectCrossedCallsAndDisconnect()
    {
        using CS = zjdesk::SessionCoordinator::ConferenceState;
        zjdesk::RoomServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const QUrl url(QString("ws://127.0.0.1:%1").arg(server.port()));
        zjdesk::SessionCoordinator alice, bob;
        QVERIFY(alice.join(url, "conference-state", "Alice", zjdesk::SessionCoordinator::RoomType::Meeting));
        QVERIFY(bob.join(url, "conference-state", "Bob", zjdesk::SessionCoordinator::RoomType::Meeting));
        QTRY_COMPARE(alice.memberCount(), 2);
        QTRY_COMPARE(bob.memberCount(), 2);
        QVERIFY(alice.startConference());
        QTRY_COMPARE(bob.conferenceState(), CS::Incoming);
        bob.stopConference();
        QTRY_COMPARE(alice.conferenceState(), CS::Idle);
        QVERIFY(alice.startConference());
        QVERIFY(bob.startConference());
        QTRY_VERIFY((alice.conferenceState() == CS::Calling && bob.conferenceState() == CS::Incoming)
            || (bob.conferenceState() == CS::Calling && alice.conferenceState() == CS::Incoming));
        alice.leave();
        QTRY_COMPARE(bob.memberCount(), 1);
        QCOMPARE(bob.conferenceState(), CS::Idle);
        QVERIFY(!bob.conferenceActive());
    }

    void conferenceDeviceFailureEndsOnlyTheCall()
    {
        using CS = zjdesk::SessionCoordinator::ConferenceState;
        zjdesk::RoomServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const QUrl url(QString("ws://127.0.0.1:%1").arg(server.port()));
        zjdesk::SessionCoordinator alice, bob;
        QVERIFY(alice.setConferenceDevices({"missing-camera-for-regression", "test", "test"}));
        QVERIFY(bob.setConferenceDevices({"test", "test", "test"}));
        QVERIFY(alice.join(url, "conference-failure", "Alice", zjdesk::SessionCoordinator::RoomType::Meeting));
        QVERIFY(bob.join(url, "conference-failure", "Bob", zjdesk::SessionCoordinator::RoomType::Meeting));
        QTRY_COMPARE(alice.memberCount(), 2);
        QVERIFY(alice.startConference());
        QTRY_COMPARE(bob.conferenceState(), CS::Incoming);
        QVERIFY(bob.acceptConference());
        QTRY_COMPARE_WITH_TIMEOUT(alice.conferenceState(), CS::Failed, 15000);
        QTRY_COMPARE(bob.conferenceState(), CS::Idle);
        QCOMPARE(alice.memberCount(), 2);
        QVERIFY(!alice.conferenceActive());
    }

    void lowBandwidthShareDeliversFramesAndControl()
    {
        QVERIFY(zjdesk::MediaEnvironment::inspect().ready);
        const auto previous = qgetenv("ZJDESK_SHARE_LOW_BANDWIDTH");
        const auto restore = qScopeGuard([&] {
            if (previous.isNull()) qunsetenv("ZJDESK_SHARE_LOW_BANDWIDTH");
            else qputenv("ZJDESK_SHARE_LOW_BANDWIDTH", previous);
        });
        qputenv("ZJDESK_SHARE_LOW_BANDWIDTH", "1");
        zjdesk::ScreenShare sender, receiver;
        zjdesk::ShareStats sent;
        QSignalSpy frames(&receiver, &zjdesk::ScreenShare::frameReady);
        QSignalSpy controls(&sender, &zjdesk::ScreenShare::controlReceived);
        bool ready = false;
        QObject callbacks;
        connect(&receiver, &zjdesk::ScreenShare::controlChannelChanged, &callbacks,
            [&](quint64, bool open) { ready = open; });
        connect(&sender, &zjdesk::ScreenShare::statisticsReady, &callbacks,
            [&](quint64, const zjdesk::ShareStats &stats) { sent = stats; });
        connect(&sender, &zjdesk::ScreenShare::negotiationReady, &receiver,
            [&](quint64, const QString &type, const QJsonObject &message) { receiver.negotiate(type, message, 9); });
        connect(&receiver, &zjdesk::ScreenShare::negotiationReady, &sender,
            [&](quint64, const QString &type, const QJsonObject &message) { sender.negotiate(type, message, 7); });
        receiver.start(false, {}, 9);
        sender.start(true, "test", 7, 60);
        QTRY_VERIFY_WITH_TIMEOUT(frames.size() >= 10 && ready && sent.congestionBitrate > 0, 15000);
        QCOMPARE(sent.targetFps, 15);
        QVERIFY(sent.size.width() <= 960 && sent.size.height() <= 540);
        QCOMPARE(sent.congestionMaximumBitrate, 800000);
        QVERIFY(sent.encoderBitrate > 0 && sent.encoderBitrate <= 640000);
        QVERIFY(sent.codec.contains("profile 0"));
        const QJsonObject probe{{"action", "input"}, {"kind", "unsupported-probe"}, {"seq", 77}};
        receiver.sendControl(probe, 9);
        QTRY_VERIFY(!controls.isEmpty());
        QCOMPARE(controls.last().at(1).toJsonObject(), probe);
        sender.stop(8);
        receiver.stop(10);
    }

    void wanShareAvoidsPeriodicKeyframeBursts_data()
    {
        QTest::addColumn<bool>("mobile");
        QTest::newRow("mobile") << true;
        QTest::newRow("desktop") << false;
    }

    void wanShareAvoidsPeriodicKeyframeBursts()
    {
        QFETCH(bool, mobile);
        const auto oldWan = qgetenv("ZJDESK_SHARE_WAN");
        const auto restore = qScopeGuard([&] {
            if (oldWan.isNull()) qunsetenv("ZJDESK_SHARE_WAN");
            else qputenv("ZJDESK_SHARE_WAN", oldWan);
        });
        if (!mobile) qputenv("ZJDESK_SHARE_WAN", "1");
        QVERIFY(zjdesk::MediaEnvironment::inspect().ready);
        zjdesk::ScreenShare sender, receiver;
        int decoded = 0;
        quint64 extraKeyframes = 0;
        quint64 framesAfterStartup = 0;
        quint64 start = 0;
        QObject callbacks;
        connect(&receiver, &zjdesk::ScreenShare::frameReady, &callbacks,
            [&](quint64, const QImage &) { ++decoded; });
        connect(&sender, &zjdesk::ScreenShare::statisticsReady, &callbacks,
            [&](quint64, const zjdesk::ShareStats &stats) {
                if (start > 0)
                {
                    framesAfterStartup = stats.processedFrames - start;
                    extraKeyframes += stats.keyframes;
                }
                else if (decoded >= 15)
                    start = stats.processedFrames;
            });
        connect(&sender, &zjdesk::ScreenShare::negotiationReady, &receiver,
            [&](quint64, const QString &type, const QJsonObject &message) { receiver.negotiate(type, message, 9); });
        connect(&receiver, &zjdesk::ScreenShare::negotiationReady, &sender,
            [&](quint64, const QString &type, const QJsonObject &message) { sender.negotiate(type, message, 7); });
        receiver.start(false, {}, 9);
        sender.start(true, "test", 7, 15, 60, mobile);
        // Cross the former five-second refresh interval on an intact VP9 stream.
        QTRY_VERIFY_WITH_TIMEOUT(framesAfterStartup >= 90 && decoded >= 90, 20000);
        QCOMPARE(extraKeyframes, quint64(0));
        sender.stop(8);
        receiver.stop(10);
    }

    void wanStalledFeedbackChangesDecodedFrameSize()
    {
        QVERIFY(zjdesk::MediaEnvironment::inspect().ready);
        const auto oldCap = qgetenv("ZJDESK_WEBRTC_MAX_BITRATE");
        const auto restore = qScopeGuard([&] {
            if (oldCap.isNull()) qunsetenv("ZJDESK_WEBRTC_MAX_BITRATE");
            else qputenv("ZJDESK_WEBRTC_MAX_BITRATE", oldCap);
        });
        qputenv("ZJDESK_WEBRTC_MAX_BITRATE", "128000");
        zjdesk::ScreenShare sender, receiver;
        QSignalSpy decisions(&sender, &zjdesk::ScreenShare::profileChanged);
        QSize decoded;
        double feedbackFps = -2;
        QObject callbacks;
        connect(&sender, &zjdesk::ScreenShare::statisticsReady, &callbacks,
            [&](quint64, const zjdesk::ShareStats &stats) { feedbackFps = stats.peerFps; });
        connect(&receiver, &zjdesk::ScreenShare::frameReady, &callbacks,
            [&](quint64, const QImage &frame) { decoded = frame.size(); });
        connect(&sender, &zjdesk::ScreenShare::negotiationReady, &receiver,
            [&](quint64, const QString &type, const QJsonObject &message) { receiver.negotiate(type, message, 9); });
        connect(&receiver, &zjdesk::ScreenShare::negotiationReady, &sender,
            [&](quint64, const QString &type, const QJsonObject &message) {
                if (type != "share" || message.value("action") != "stats")
                    sender.negotiate(type, message, 7);
            });
        receiver.start(false, {}, 9);
        sender.start(true, "test-hd", 7, 0, 60, true);
        QTRY_COMPARE_WITH_TIMEOUT(decoded, QSize(1920, 1080), 15000);
        // Android can report zero counters for several seconds while ICE is connecting.
        const QJsonObject connecting{{"action", "stats"}, {"revision", 1}, {"fps", 0},
            {"packetsReceived", 0}, {"packetsLost", 0}};
        sender.negotiate("share", connecting, 7);
        feedbackFps = -2;
        QTRY_VERIFY_WITH_TIMEOUT(feedbackFps != -2, 3000);
        QCOMPARE(feedbackFps, -1.0);
        const QJsonObject stalled{{"action", "stats"}, {"revision", 1}, {"fps", 0},
            {"packetsReceived", 238}, {"packetsLost", 1051}};
        sender.negotiate("share", stalled, 7);
        sender.negotiate("share", stalled, 7);
        QTRY_VERIFY_WITH_TIMEOUT(!decisions.isEmpty(), 3000);
        const auto decision = decisions.first().at(1).toJsonObject();
        QCOMPARE(decision.value("reason").toString(), QString("wan-receiver-stalled"));
        QCOMPARE(decision.value("targetFps").toInt(), 5);
        QTRY_COMPARE_WITH_TIMEOUT(decoded, QSize(640, 360), 15000);
        sender.stop(8);
        receiver.stop(10);
    }

    void gccCapConstrainsNegotiatedPacerAndEncoder()
    {
        QVERIFY(zjdesk::MediaEnvironment::inspect().ready);
        const auto oldGcc = qgetenv("ZJDESK_WEBRTC_GCC");
        const auto oldCap = qgetenv("ZJDESK_WEBRTC_MAX_BITRATE");
        const auto restore = qScopeGuard([&] {
            if (oldGcc.isNull()) qunsetenv("ZJDESK_WEBRTC_GCC");
            else qputenv("ZJDESK_WEBRTC_GCC", oldGcc);
            if (oldCap.isNull()) qunsetenv("ZJDESK_WEBRTC_MAX_BITRATE");
            else qputenv("ZJDESK_WEBRTC_MAX_BITRATE", oldCap);
        });
        qputenv("ZJDESK_WEBRTC_GCC", "1");
        qputenv("ZJDESK_WEBRTC_MAX_BITRATE", "512000");
        zjdesk::ScreenShare sender, receiver;
        zjdesk::ShareStats sent;
        QSignalSpy frames(&receiver, &zjdesk::ScreenShare::frameReady);
        connect(&sender, &zjdesk::ScreenShare::statisticsReady, this,
            [&](quint64, const zjdesk::ShareStats &stats) { sent = stats; });
        connect(&sender, &zjdesk::ScreenShare::negotiationReady, &receiver,
            [&](quint64, const QString &type, const QJsonObject &message) { receiver.negotiate(type, message, 9); });
        connect(&receiver, &zjdesk::ScreenShare::negotiationReady, &sender,
            [&](quint64, const QString &type, const QJsonObject &message) { sender.negotiate(type, message, 7); });
        receiver.start(false, {}, 9);
        sender.start(true, "test", 7, 30);
        QTRY_VERIFY_WITH_TIMEOUT(!frames.isEmpty() && sent.congestionBitrate > 0, 15000);
        QCOMPARE(sent.congestionMinimumBitrate, 128000);
        QCOMPARE(sent.congestionMaximumBitrate, 512000);
        QVERIFY(sent.congestionBitrate >= 128000 && sent.congestionBitrate <= 512000);
        QVERIFY(sent.encoderBitrate > 0 && sent.encoderBitrate <= 409600);
        QCOMPARE(sent.timingDiagnostics().value("congestion").toObject().value("maximumBitrate").toInt(), 512000);
        sender.stop(8);
        receiver.stop(10);
    }

    void invalidGccCapFailsBeforeCapture_data()
    {
        QTest::addColumn<QByteArray>("mode");
        QTest::addColumn<QByteArray>("cap");
        QTest::newRow("missing-gcc") << QByteArray() << QByteArray("512000");
        QTest::newRow("invalid-integer") << QByteArray("1") << QByteArray("garbage");
        QTest::newRow("out-of-range") << QByteArray("tcp") << QByteArray("127999");
    }

    void invalidGccCapFailsBeforeCapture()
    {
        QVERIFY(zjdesk::MediaEnvironment::inspect().ready);
        QFETCH(QByteArray, mode);
        QFETCH(QByteArray, cap);
        const auto oldGcc = qgetenv("ZJDESK_WEBRTC_GCC");
        const auto oldCap = qgetenv("ZJDESK_WEBRTC_MAX_BITRATE");
        const auto restore = qScopeGuard([&] {
            if (oldGcc.isNull()) qunsetenv("ZJDESK_WEBRTC_GCC");
            else qputenv("ZJDESK_WEBRTC_GCC", oldGcc);
            if (oldCap.isNull()) qunsetenv("ZJDESK_WEBRTC_MAX_BITRATE");
            else qputenv("ZJDESK_WEBRTC_MAX_BITRATE", oldCap);
        });
        qputenv("ZJDESK_WEBRTC_GCC", mode);
        qputenv("ZJDESK_WEBRTC_MAX_BITRATE", cap);
        zjdesk::ScreenShare sender;
        QSignalSpy status(&sender, &zjdesk::ScreenShare::statusChanged);
        QSignalSpy frames(&sender, &zjdesk::ScreenShare::frameReady);
        sender.start(true, "test", 7, 30);
        QTRY_VERIFY(!status.isEmpty());
        QCOMPARE(status.last().at(1).toString(), QString("failed"));
        QVERIFY(status.last().at(2).toString().contains("ZJDESK_WEBRTC_MAX_BITRATE"));
        QVERIFY(frames.isEmpty());
    }

    void invalidMediaLocalAddressFailsWithoutStartingCapture()
    {
        QVERIFY(zjdesk::MediaEnvironment::inspect().ready);
        const bool wasSet = qEnvironmentVariableIsSet("ZJDESK_WEBRTC_LOCAL_ADDRESS");
        const auto previous = qgetenv("ZJDESK_WEBRTC_LOCAL_ADDRESS");
        const auto restore = qScopeGuard([&] {
            if (wasSet)
                qputenv("ZJDESK_WEBRTC_LOCAL_ADDRESS", previous);
            else
                qunsetenv("ZJDESK_WEBRTC_LOCAL_ADDRESS");
        });
        qputenv("ZJDESK_WEBRTC_LOCAL_ADDRESS", "invalid-local-address");
        zjdesk::ScreenShare sender;
        QSignalSpy status(&sender, &zjdesk::ScreenShare::statusChanged);
        QSignalSpy frames(&sender, &zjdesk::ScreenShare::frameReady);
        sender.start(true, "test", 7, 30);
        QTRY_VERIFY(!status.isEmpty());
        QCOMPARE(status.last().at(0).toULongLong(), quint64(7));
        QCOMPARE(status.last().at(1).toString(), QString("failed"));
        QCOMPARE(status.last().at(2).toString(), QStringLiteral("指定的媒体本地地址不可用"));
        QCOMPARE(frames.size(), 0);
    }

    void physicalDesktopSenderWithoutWindow()
    {
#ifndef Q_OS_LINUX
        QSKIP("Linux physical desktop sender only");
#else
        if (qEnvironmentVariable("ZJDESK_PHYSICAL_SENDER") != "1")
            QSKIP("Explicit physical desktop validation only; opens no test windows");
        zjdesk::SessionCoordinator sender;
        connect(&sender, &zjdesk::SessionCoordinator::shareChanged, this, [&] {
            qInfo() << "Physical sender state" << int(sender.shareState()) << sender.shareDetail();
        });
        connect(&sender, &zjdesk::SessionCoordinator::shareStatisticsChanged, this,
            [](const zjdesk::ShareStats &stats) {
                qInfo().noquote() << "Physical sender timings"
                    << QJsonDocument(stats.timingDiagnostics()).toJson(QJsonDocument::Compact);
            });
        QVERIFY(sender.join(QUrl(qEnvironmentVariable("ZJDESK_TEST_SERVER")), "physical-first-frame", "Linux"));
        QTRY_VERIFY_WITH_TIMEOUT(sender.memberCount() == 2
            || sender.state() == zjdesk::SessionCoordinator::State::Failed, 60000);
        QVERIFY2(sender.memberCount() == 2, qPrintable(sender.detail()));
        for (int cycle = 0; cycle < 3; ++cycle)
        {
            QVERIFY(sender.startScreenShare());
            QTRY_COMPARE_WITH_TIMEOUT(sender.shareState(), Preview::Running, 15000);
            QTRY_COMPARE_WITH_TIMEOUT(sender.shareStats().transport,
                qEnvironmentVariable("ZJDESK_TEST_TRANSPORT", "TCP"), 5000);
            QTRY_VERIFY_WITH_TIMEOUT(sender.shareState() == Preview::Stopped || sender.shareState() == Preview::Failed, 45000);
            QVERIFY2(sender.shareState() == Preview::Stopped, qPrintable(sender.shareDetail()));
            QTest::qWait(500);
        }
        sender.leave();
#endif
    }

    void receiverReportsFeedbackBeforeFirstFrame()
    {
        QVERIFY(zjdesk::MediaEnvironment::inspect().ready);
        zjdesk::ScreenShare receiver;
        QSignalSpy frames(&receiver, &zjdesk::ScreenShare::frameReady);
        QSignalSpy statistics(&receiver, &zjdesk::ScreenShare::statisticsReady);
        QSignalSpy feedback(&receiver, &zjdesk::ScreenShare::negotiationReady);
        receiver.start(false, {}, 9);
        receiver.negotiate("share", {{"action", "profile"}, {"revision", 7}, {"fps", 60}}, 9);
        QTRY_VERIFY_WITH_TIMEOUT(!feedback.isEmpty(), 4000);
        QVERIFY(frames.isEmpty());
        QVERIFY(!statistics.isEmpty());
        const auto message = feedback.last().at(2).toJsonObject();
        QCOMPARE(feedback.last().at(1).toString(), QString("share"));
        QCOMPARE(message.value("action").toString(), QString("stats"));
        QCOMPARE(message.value("revision").toInt(), 7);
        QCOMPARE(message.value("fps").toDouble(), 0.0);
        receiver.stop(10);
    }

    void lateStopAfterMediaFailureMatchesOnlyTheFailedStream()
    {
        zjdesk::RoomServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const QUrl url(QString("ws://127.0.0.1:%1").arg(server.port()));
        zjdesk::SessionCoordinator alice;
        zjdesk::SignalingClient bob;
        QSignalSpy connected(&bob, &zjdesk::SignalingClient::connected);
        bob.open(url);
        QTRY_VERIFY(!connected.isEmpty());
        QVERIFY(bob.send({"join", {{"roomId", "late-stop"}, {"name", "Bob"}}}));
        QVERIFY(alice.join(url, "late-stop", "Alice"));
        QTRY_COMPARE(alice.memberCount(), 2);
        QSignalSpy negotiations(&bob, &zjdesk::SignalingClient::messageReceived);
        const bool wasSet = qEnvironmentVariableIsSet("ZJDESK_WEBRTC_LOCAL_ADDRESS");
        const auto previous = qgetenv("ZJDESK_WEBRTC_LOCAL_ADDRESS");
        const auto restoreAddress = [&] {
            if (wasSet)
                qputenv("ZJDESK_WEBRTC_LOCAL_ADDRESS", previous);
            else
                qunsetenv("ZJDESK_WEBRTC_LOCAL_ADDRESS");
        };
        const auto restore = qScopeGuard(restoreAddress);
        qputenv("ZJDESK_WEBRTC_LOCAL_ADDRESS", "invalid-local-address");
        QVERIFY(alice.startScreenShare("test"));
        QTRY_COMPARE(alice.shareState(), Preview::Failed);
        QTRY_VERIFY(!negotiations.isEmpty());
        QString failedId;
        for (const auto &event : negotiations)
        {
            const auto message = qvariant_cast<zjdesk::protocol::Message>(event.at(0));
            if (message.type == "share" && message.payload.value("action") == "start")
                failedId = message.payload.value("streamId").toString();
        }
        QVERIFY(!failedId.isEmpty());
        restoreAddress();
        QVERIFY(bob.send({"share", {{"action", "stop"}, {"streamId", "different-stream"}}}));
        QTest::qWait(100);
        QCOMPARE(alice.shareState(), Preview::Failed);
        QVERIFY(bob.send({"share", {{"action", "stop"}, {"streamId", failedId}}}));
        QTRY_COMPARE(alice.shareState(), Preview::Stopped);
        QVERIFY(alice.startScreenShare("test"));
        QCOMPARE(alice.shareState(), Preview::Starting);
        QVERIFY(bob.send({"share", {{"action", "stop"}, {"streamId", failedId}}}));
        QTest::qWait(100);
        QVERIFY(alice.shareState() == Preview::Starting || alice.shareState() == Preview::Running);
        alice.stopScreenShare();
        QTRY_COMPARE(alice.shareState(), Preview::Stopped);
    }

    void sharedFramesSurvivePipelineRestartAndDetachOnWrite()
    {
        QVERIFY(zjdesk::MediaEnvironment::inspect().ready);
        zjdesk::ScreenShare sender, receiver;
        quint64 senderEpoch = 1, receiverEpoch = 10;
        QImage latest;
        QList<QImage> retained, snapshots;
        connect(&receiver, &zjdesk::ScreenShare::frameReady, this,
            [&](quint64 epoch, const QImage &image) {
                if (epoch == receiverEpoch)
                    latest = image;
            });
        connect(&sender, &zjdesk::ScreenShare::negotiationReady, &receiver,
            [&](quint64, const QString &type, const QJsonObject &message) {
                receiver.negotiate(type, message, receiverEpoch);
            });
        connect(&receiver, &zjdesk::ScreenShare::negotiationReady, &sender,
            [&](quint64, const QString &type, const QJsonObject &message) {
                sender.negotiate(type, message, senderEpoch);
            });
        for (int restart = 0; restart < 3; ++restart)
        {
            receiver.start(false, {}, receiverEpoch);
            sender.start(true, "test", senderEpoch, 60);
            QTRY_VERIFY_WITH_TIMEOUT(!latest.isNull(), 15000);
            for (int sample = 0; sample < 4; ++sample)
            {
                retained.append(latest);
                snapshots.append(latest.copy());
                QTest::qWait(100);
            }
            sender.stop(++senderEpoch);
            receiver.stop(++receiverEpoch);
            QTest::qWait(200);
            latest = {};
            for (int i = 0; i < retained.size(); ++i)
                QCOMPARE(retained.at(i), snapshots.at(i));
            auto writable = retained.last();
            writable.fill(Qt::magenta);
            QCOMPARE(retained.last(), snapshots.last());
            QVERIFY(writable != retained.last());
        }
    }

    void lossFeedbackChangesEncoderBudgetAndRejectsStaleRevision()
    {
        QVERIFY(zjdesk::MediaEnvironment::inspect().ready);
        zjdesk::ScreenShare sender, receiver;
        zjdesk::ShareStats sent, received;
        connect(&sender, &zjdesk::ScreenShare::statisticsReady, this,
            [&](quint64, const zjdesk::ShareStats &stats) { sent = stats; });
        connect(&receiver, &zjdesk::ScreenShare::statisticsReady, this,
            [&](quint64, const zjdesk::ShareStats &stats) { received = stats; });
        connect(&sender, &zjdesk::ScreenShare::negotiationReady, &receiver,
            [&](quint64, const QString &type, const QJsonObject &message) { receiver.negotiate(type, message, 9); });
        connect(&receiver, &zjdesk::ScreenShare::negotiationReady, &sender,
            [&](quint64, const QString &type, const QJsonObject &message) {
                if (type != "share")
                    sender.negotiate(type, message, 7);
            });
        receiver.start(false, {}, 9);
        sender.start(true, "test", 7, 120);
        QTRY_VERIFY_WITH_TIMEOUT(sent.maxEncodedFrameBytes > 0 && received.codecMeanMs >= 0, 15000);
        QVERIFY(sent.codecMeanMs >= 0);
        QVERIFY(sent.codecMaxMs >= sent.codecMeanMs);
        QVERIFY(received.outputGapMaxMs > 0);
        QCOMPARE(received.copyMaxMs, 0.0);
        QCOMPARE(received.decoder, QString("vp9dec"));
        QVERIFY(!received.hardwareDecoder);
        QCOMPARE(sent.codecProfile, QString("1"));
        QCOMPARE(received.codecOutputFormat, QString("Y444"));
        QVERIFY(!received.codecOutputMemory.isEmpty());
        QVERIFY(sent.captureToEncoderTiming.samples > 0);
        QVERIFY(received.codecTiming.samples > 0);
        QVERIFY(received.decodedToSinkTiming.samples > 0);
        QVERIFY(received.sinkToPullTiming.samples > 0);
        QVERIFY(received.frameMapTiming.samples > 0);
        QVERIFY(received.mailboxTiming.samples > 0);
        QVERIFY(received.workerPollTiming.samples > 0);
        QVERIFY(received.workerPollGapTiming.samples > 0);
        QVERIFY(received.deliveredFrameId > 0);
        QCOMPARE(received.timingDiagnostics().value("scope").toString(), QString("stream-cumulative"));
        QVERIFY(sent.sendBufferBytes > 0);
        QVERIFY(received.receiveBufferBytes > 0);
        QCOMPARE(sent.rtcpFeedbackBudget, 64000);
        QCOMPARE(received.rtcpFeedbackBudget, 64000);
        QCOMPARE(received.size, QSize(640, 480));
        const int initial = sent.encoderBitrate;
        const int initialQuantizer = sent.encoderQuantizer;
        QVERIFY(initial > 2000000);
        auto feedback = [&](int revision, qint64 packets, qint64 lost) {
            sender.negotiate("share", {{"action", "stats"}, {"revision", revision}, {"fps", 60},
                {"packetsReceived", packets}, {"packetsLost", lost}}, 7);
        };
        feedback(sent.revision, 1000, 0);
        feedback(sent.revision, 1980, 20);
        feedback(sent.revision - 1, 2960, 40);
        QTest::qWait(1100);
        QCOMPARE(sent.encoderBitrate, initial);
        feedback(sent.revision, 2960, 40);
        QTRY_COMPARE_WITH_TIMEOUT(sent.encoderBitrate, qMax(2000000, initial * 85 / 100), 4000);
        if (sent.hardwareEncoder)
            QVERIFY(sent.encoderQuantizer > initialQuantizer && sent.encoderQuantizer <= 16);
        QCOMPARE(sent.targetFps, 120);
        QCOMPARE(received.size, QSize(640, 480));
        sender.stop(8);
        receiver.stop(10);
    }

    void dataChannelTransportsBothDirectionsAndRejectsOldEpoch()
    {
        QVERIFY(zjdesk::MediaEnvironment::inspect().ready);
        zjdesk::ScreenShare sender, receiver;
        QSignalSpy senderReady(&sender, &zjdesk::ScreenShare::controlChannelChanged);
        QSignalSpy receiverReady(&receiver, &zjdesk::ScreenShare::controlChannelChanged);
        QSignalSpy atSender(&sender, &zjdesk::ScreenShare::controlReceived);
        QSignalSpy atReceiver(&receiver, &zjdesk::ScreenShare::controlReceived);
        QSignalSpy filesAtSender(&sender, &zjdesk::ScreenShare::fileReceived);
        QSignalSpy filesAtReceiver(&receiver, &zjdesk::ScreenShare::fileReceived);
        zjdesk::ShareStats sent;
        connect(&sender, &zjdesk::ScreenShare::statisticsReady, this,
            [&](quint64, const zjdesk::ShareStats &stats) { sent = stats; });
        QString offeredSdp, answeredSdp;
        connect(&sender, &zjdesk::ScreenShare::negotiationReady, &receiver,
            [&](quint64, const QString &type, const QJsonObject &message) {
                if (type == "offer")
                    offeredSdp = message.value("sdp").toString();
                receiver.negotiate(type, message, 9);
            });
        connect(&receiver, &zjdesk::ScreenShare::negotiationReady, &sender,
            [&](quint64, const QString &type, const QJsonObject &message) {
                if (type == "answer")
                    answeredSdp = message.value("sdp").toString();
                sender.negotiate(type, message, 7);
            });
        receiver.start(false, {}, 9);
        sender.start(true, "test", 7);
        QTRY_VERIFY_WITH_TIMEOUT(!senderReady.isEmpty() && !receiverReady.isEmpty(), 15000);
        QVERIFY(senderReady.last().at(1).toBool());
        QVERIFY(receiverReady.last().at(1).toBool());
        const QJsonObject filePacket{{"action", "entry"}, {"data", QString(22000, 'a')}};
        sender.sendFile(filePacket, 7);
        QTRY_COMPARE(filesAtReceiver.size(), 1);
        QCOMPARE(filesAtReceiver.first().at(1).toJsonObject(), filePacket);
        receiver.sendFile({{"action", "read"}}, 9);
        QTRY_COMPARE(filesAtSender.size(), 1);
        sender.sendFile(filePacket, 6);
        sender.sendFile({{"data", QString(33000, 'a')}}, 7);
        sender.sendControl({{"action", "oversized-control"}, {"data", QString(5000, 'a')}}, 7);
        QTRY_VERIFY_WITH_TIMEOUT(sent.controlRttMs >= 0 && sent.transportExcessMs >= 0, 5000);
        QCOMPARE(atSender.size(), 0);
        QCOMPARE(atReceiver.size(), 0);
        if (qEnvironmentVariable("ZJDESK_WEBRTC_GCC") == "1"
            || qEnvironmentVariable("ZJDESK_WEBRTC_GCC") == "tcp")
        {
            for (const auto &sdp : {offeredSdp, answeredSdp})
                QVERIFY2(sdp.contains("transport-wide-cc-extensions-01")
                    && sdp.contains("a=rtcp-fb:96 transport-cc"), qPrintable(sdp));
            QVERIFY(sent.congestionBitrate >= 2000000 && sent.congestionBitrate <= 40000000);
            QVERIFY(sent.pacedBytes >= 0);
            qInfo() << "Negotiated TWCC with GCC estimate" << sent.congestionBitrate;
        }
        for (const auto &sdp : {offeredSdp, answeredSdp})
        {
            QVERIFY2(sdp.contains("a=rtcp-fb:96 nack\r\n"), qPrintable(sdp));
            QVERIFY2(sdp.contains("rtx/90000"), qPrintable(sdp));
            QVERIFY2(sdp.contains("red/90000") && sdp.contains("ulpfec/90000"), qPrintable(sdp));
        }
        sender.sendControl({{"action", "capabilities"}, {"control", true}}, 7);
        QTRY_COMPARE(atReceiver.size(), 1);
        QCOMPARE(atReceiver.last().at(0).toULongLong(), quint64(9));
        QVERIFY(atReceiver.last().at(1).toJsonObject().value("control").toBool());
        receiver.sendControl({{"action", "request"}}, 9);
        QTRY_COMPARE(atSender.size(), 1);
        QCOMPARE(atSender.last().at(1).toJsonObject().value("action").toString(), QString("request"));
        // Position bursts may collapse, but the last position must precede each discrete event.
        atReceiver.clear();
        for (int i = 1; i <= 1000; ++i)
            sender.sendControl({{"action", "input"}, {"kind", "move"}, {"epoch", "3"}, {"sequence", i}}, 7);
        sender.sendControl({{"action", "input"}, {"kind", "button"}, {"epoch", "3"}, {"sequence", 1001}}, 7);
        for (int i = 1002; i <= 2000; ++i)
            sender.sendControl({{"action", "input"}, {"kind", "move"}, {"epoch", "3"}, {"sequence", i}}, 7);
        sender.sendControl({{"action", "input"}, {"kind", "release"}, {"epoch", "3"}, {"sequence", 2001}}, 7);
        QTRY_VERIFY_WITH_TIMEOUT(!atReceiver.isEmpty()
            && atReceiver.last().at(1).toJsonObject().value("sequence").toInt() == 2001, 5000);
        QVERIFY(atReceiver.size() < 2001);
        int previous = 0;
        bool button = false, release = false;
        for (const auto &arguments : atReceiver)
        {
            const auto message = arguments.at(1).toJsonObject();
            const int sequence = message.value("sequence").toInt();
            QVERIFY(sequence > previous);
            if (message.value("kind") == "button")
            {
                QCOMPARE(previous, 1000);
                button = true;
            }
            if (message.value("kind") == "release")
            {
                QCOMPARE(previous, 2000);
                release = true;
            }
            previous = sequence;
        }
        QVERIFY(button && release);
        const int receivedCount = atReceiver.size();
        sender.sendControl({{"action", "old-stream"}}, 6);
        QTest::qWait(100);
        QCOMPARE(atReceiver.size(), receivedCount);
        QCOMPARE(filesAtReceiver.size(), 1);
        receiver.stop(10);
        sender.stop(8);
        QTest::qWait(100);
    }

    void temporaryStartupDisplayDelayKeepsNativeFrameRate()
    {
        zjdesk::RoomServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const QUrl url(QString("ws://127.0.0.1:%1").arg(server.port()));
        zjdesk::SessionCoordinator sender, receiver;
        QVERIFY(sender.join(url, "warmup", "Sender"));
        QVERIFY(receiver.join(url, "warmup", "Receiver"));
        QTRY_COMPARE(sender.memberCount(), 2);
        quint64 delivered = 0;
        connect(&receiver, &zjdesk::SessionCoordinator::shareFrame, this,
            [&](const QImage &image) { if (!image.isNull()) ++delivered; });
        QVERIFY(sender.startScreenShare("test"));
        QTRY_COMPARE_WITH_TIMEOUT(receiver.shareState(), Preview::Running, 15000);
        QTimer display;
        bool warmingUp = true;
        bool displayActive = true;
        connect(&display, &QTimer::timeout, &receiver,
            [&] { receiver.reportSharePresentation(warmingUp ? 0 : delivered, displayActive); });
        display.start(1000);
        QTest::qWait(6500);
        QCOMPARE(sender.shareStats().targetFps, 60);
        warmingUp = false;
        QTest::qWait(5000);
        QCOMPARE(sender.shareStats().targetFps, 60);
        QCOMPARE(receiver.shareStats().size, QSize(640, 480));
        displayActive = false;
        warmingUp = true;
        QTest::qWait(6500);
        QCOMPARE(sender.shareStats().targetFps, 60);
        QCOMPARE(receiver.shareStats().size, QSize(640, 480));
        QCOMPARE(receiver.shareStats().presentedFps, -1);
        displayActive = true;
        warmingUp = false;
        QTest::qWait(2000);
        QCOMPARE(sender.shareStats().targetFps, 60);
        QTRY_VERIFY_WITH_TIMEOUT(receiver.shareStats().presentedFps > 50, 4000);
        display.stop();
        sender.stopScreenShare();
        QTRY_COMPARE(receiver.shareState(), Preview::Stopped);
    }

    void slowReceiverChangesFrameRateAndResolutionWithoutRestart()
    {
        zjdesk::RoomServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const QUrl url(QString("ws://127.0.0.1:%1").arg(server.port()));
        zjdesk::SessionCoordinator sender, receiver;
        QVERIFY(sender.join(url, "adaptive", "Sender"));
        QVERIFY(receiver.join(url, "adaptive", "Receiver"));
        QTRY_COMPARE(sender.memberCount(), 2);
        QSize lastFrameSize;
        quint64 delivered = 0;
        QDir().mkpath("output");
        QFile trace("output/share-resolution-recovery.txt");
        QVERIFY(trace.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QElapsedTimer elapsed;
        elapsed.start();
        QTimer sampling;
        connect(&sampling, &QTimer::timeout, this, [&] {
            const auto sent = sender.shareStats();
            const auto received = receiver.shareStats();
            trace.write(QString("%1 ms sender=%2x%3@%4 encoded=%5 receiver=%6x%7@%8 decoded=%9 frame=%10x%11 %12 | %13\n")
                .arg(elapsed.elapsed()).arg(sent.size.width()).arg(sent.size.height()).arg(sent.targetFps)
                .arg(sent.processedFps).arg(received.size.width()).arg(received.size.height())
                .arg(received.targetFps).arg(received.processedFps).arg(lastFrameSize.width())
                .arg(lastFrameSize.height()).arg(sender.shareDetail(), receiver.shareDetail()).toUtf8());
            trace.flush();
        });
        sampling.start(1000);
        connect(&receiver, &zjdesk::SessionCoordinator::shareFrame, this,
            [&](const QImage &image) {
                if (!image.isNull())
                {
                    lastFrameSize = image.size();
                    ++delivered;
                }
            });
        QVERIFY(sender.startScreenShare("test"));
        QTRY_COMPARE_WITH_TIMEOUT(receiver.shareState(), Preview::Running, 20000);
        QTimer slowDisplay;
        connect(&slowDisplay, &QTimer::timeout, &receiver,
            [&receiver] { receiver.reportSharePresentation(0); });
        slowDisplay.start(1000);
        QTRY_COMPARE_WITH_TIMEOUT(sender.shareStats().targetFps, 24, 60000);
        QTRY_COMPARE(receiver.shareStats().targetFps, 24);
        QCOMPARE(lastFrameSize, QSize(640, 480));
        QTRY_VERIFY_WITH_TIMEOUT(lastFrameSize == QSize(480, 360), 45000);
        QCOMPARE(sender.shareState(), Preview::Running);
        QCOMPARE(receiver.shareState(), Preview::Running);
        QVERIFY(sender.screenActive());
        slowDisplay.stop();
        QTimer healthyDisplay;
        connect(&healthyDisplay, &QTimer::timeout, &receiver,
            [&] { receiver.reportSharePresentation(delivered); });
        healthyDisplay.start(1000);
        QTRY_VERIFY_WITH_TIMEOUT(lastFrameSize == QSize(640, 480), 45000);
        QCOMPARE(receiver.shareState(), Preview::Running);
        healthyDisplay.stop();
        sender.stopScreenShare();
        QTRY_COMPARE(receiver.shareState(), Preview::Stopped);
    }

    void cameraModeUsesResolutionBeforeFrameRate()
    {
        QVERIFY(zjdesk::MediaEnvironment::inspect().ready);
        auto mode = zjdesk::maximumCameraMode("video/x-raw,format=NV12,width=640,height=480,framerate=120/1;"
            "video/x-raw,format=YUY2,width=1920,height=1080,framerate=(fraction){15/1,30/1};"
            "video/x-raw,format=NV12,width=1920,height=1080,framerate=30000/1001");
        QCOMPARE(mode.size, QSize(1920, 1080));
        QCOMPARE(mode.fpsNumerator, 30);
        QCOMPARE(mode.fpsDenominator, 1);
        QVERIFY(mode.caps.contains("YUY2"));
        mode = zjdesk::maximumCameraMode("image/jpeg,width=3840,height=2160,framerate=15/1;"
            "video/x-raw,width=1920,height=1080,framerate=60/1");
        QCOMPARE(mode.size, QSize(3840, 2160));
        QVERIFY(mode.jpeg);
        mode = zjdesk::maximumCameraMode("video/x-raw,width=(int)[320,1280],height=(int)[240,720],"
            "framerate=(fraction)[1/1,60/1]");
        QCOMPARE(mode.size, QSize(1280, 720));
        QCOMPARE(mode.fpsNumerator, 60);
        QVERIFY(zjdesk::maximumCameraMode("video/x-raw").caps.isEmpty());
    }

    void screenVideoTravelsThroughWebRtcAndRestarts()
    {
        zjdesk::RoomServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const QUrl url(QString("ws://127.0.0.1:%1").arg(server.port()));
        zjdesk::SessionCoordinator alice, bob;
        QVERIFY(!alice.startScreenShare("test"));
        QVERIFY(alice.join(url, "share", "Alice"));
        QVERIFY(bob.join(url, "share", "Bob"));
        QTRY_COMPARE(alice.memberCount(), 2);
        QSignalSpy frames(&bob, &zjdesk::SessionCoordinator::shareFrame);
        QSignalSpy negotiations(&bob, &zjdesk::SessionCoordinator::negotiationReceived);
        QString oldId;
        for (int cycle = 0; cycle < 3; ++cycle)
        {
            QVERIFY(alice.startScreenShare("test"));
            QTRY_VERIFY_WITH_TIMEOUT(bob.shareState() == Preview::Running
                || bob.shareState() == Preview::Failed, 20000);
            QVERIFY2(bob.shareState() == Preview::Running, qPrintable(bob.shareDetail()));
            QTRY_COMPARE(alice.shareState(), Preview::Running);
            QVERIFY(bob.receivingScreen());
            QVERIFY(!bob.startScreenShare("test"));
            if (!oldId.isEmpty())
            {
                QVERIFY(alice.sendNegotiation("offer", {{"streamId", oldId}, {"sdp", "invalid-old-sdp"}}));
                QTest::qWait(100);
                QCOMPARE(bob.shareState(), Preview::Running);
            }
            QTRY_VERIFY(!frames.isEmpty());
            const auto first = qvariant_cast<QImage>(frames.last().at(0));
            QCOMPARE(first.size(), QSize(640, 480));
            QTest::qWait(250);
            QVERIFY(first != qvariant_cast<QImage>(frames.last().at(0)));
            QVERIFY(!negotiations.isEmpty());
            for (const auto &event : negotiations)
            {
                const auto message = qvariant_cast<zjdesk::protocol::Message>(event.at(0));
                if (message.type == "offer")
                    oldId = message.payload.value("streamId").toString();
            }
            QVERIFY(!oldId.isEmpty());
            alice.stopScreenShare();
            QTRY_COMPARE(alice.shareState(), Preview::Stopped);
            QTRY_COMPARE(bob.shareState(), Preview::Stopped);
            frames.clear();
            QVERIFY(alice.sendNegotiation("ice", {{"streamId", oldId}, {"candidate", "old"}, {"sdpMLineIndex", 0}}));
            QTest::qWait(100);
            QCOMPARE(frames.size(), 0);
            negotiations.clear();
        }
        QVERIFY(bob.startScreenShare("test"));
        QTRY_COMPARE_WITH_TIMEOUT(alice.shareState(), Preview::Running, 20000);
        bob.leave();
        QTRY_COMPARE(alice.memberCount(), 1);
        QTRY_COMPARE(alice.shareState(), Preview::Stopped);
    }

    void simultaneousShareAndCancelAreStable()
    {
        zjdesk::RoomServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const QUrl url(QString("ws://127.0.0.1:%1").arg(server.port()));
        zjdesk::SessionCoordinator alice, bob;
        QVERIFY(alice.join(url, "collision", "Alice"));
        QVERIFY(bob.join(url, "collision", "Bob"));
        QTRY_COMPARE(alice.memberCount(), 2);
        QVERIFY(alice.startScreenShare("test"));
        QVERIFY(bob.startScreenShare("test"));
        QTRY_COMPARE_WITH_TIMEOUT(alice.shareState(), Preview::Running, 20000);
        QTRY_COMPARE_WITH_TIMEOUT(bob.shareState(), Preview::Running, 20000);
        QVERIFY(alice.receivingScreen() != bob.receivingScreen());
        alice.stopScreenShare();
        QTRY_COMPARE(alice.shareState(), Preview::Stopped);
        QTRY_COMPARE(bob.shareState(), Preview::Stopped);
        QVERIFY(alice.startScreenShare("test"));
        alice.stopScreenShare();
        QTRY_COMPARE(alice.shareState(), Preview::Stopped);
        QTRY_COMPARE(bob.shareState(), Preview::Stopped);
        QTest::qWait(200);
        QVERIFY(!alice.screenActive());
        QVERIFY(!bob.screenActive());
        QVERIFY(alice.startScreenShare("test"));
        QTRY_COMPARE_WITH_TIMEOUT(bob.shareState(), Preview::Running, 20000);
        server.close();
        QTRY_COMPARE(alice.state(), zjdesk::SessionCoordinator::State::Failed);
        QTRY_COMPARE(bob.state(), zjdesk::SessionCoordinator::State::Failed);
        QTRY_COMPARE(alice.shareState(), Preview::Stopped);
        QTRY_COMPARE(bob.shareState(), Preview::Stopped);
    }
    void testSourceProducesOwnedFramesAndRestarts()
    {
        zjdesk::SessionCoordinator session;
        QSignalSpy frames(&session, &zjdesk::SessionCoordinator::previewFrame);
        for (int i = 0; i < 5; ++i)
        {
            QVERIFY(session.startPreview("test"));
            QTRY_COMPARE_WITH_TIMEOUT(session.previewState(), Preview::Running, 10000);
            QTRY_VERIFY(!frames.isEmpty());
            const auto frame = qvariant_cast<QImage>(frames.last().at(0));
            QCOMPARE(frame.size(), QSize(640, 480));
            QVERIFY(frame.pixelColor(10, 10).isValid());
            session.stopPreview();
            QTRY_COMPARE(session.previewState(), Preview::Stopped);
            QCOMPARE(session.previewStats().pendingFrames, 0);
            frames.clear();
            QTest::qWait(100);
            QCOMPARE(frames.count(), 0);
            QVERIFY(!frame.isNull());
        }
    }

    void slowConsumerKeepsLatestFrameOnly()
    {
        zjdesk::SessionCoordinator session;
        QVERIFY(session.startPreview("test"));
        QTRY_COMPARE(session.previewState(), Preview::Running);
        QThread::msleep(500);
        const auto stats = session.previewStats();
        QCOMPARE(stats.pendingFrames, 1);
        QVERIFY(stats.droppedFrames > 0);
        session.stopPreview();
        QTRY_COMPARE(session.previewState(), Preview::Stopped);
    }

    void cancelAndInvalidDeviceDoNotReviveOldPreview()
    {
        zjdesk::SessionCoordinator session;
        QVERIFY(session.startPreview("test"));
        session.stopPreview();
        QTRY_COMPARE(session.previewState(), Preview::Stopped);
        QTest::qWait(100);
        QCOMPARE(session.previewState(), Preview::Stopped);
        QVERIFY(session.startPreview("missing-camera"));
        QTRY_COMPARE(session.previewState(), Preview::Failed);
        QVERIFY(!session.previewDetail().isEmpty());
        QVERIFY(session.startPreview("test"));
        QTRY_COMPARE(session.previewState(), Preview::Running);
        session.leave();
        QTRY_COMPARE(session.previewState(), Preview::Stopped);
    }

    void devicesAndSilentAudioTest()
    {
        zjdesk::SessionCoordinator session;
        QSignalSpy devices(&session, &zjdesk::SessionCoordinator::devicesChanged);
        session.refreshDevices();
        QTRY_VERIFY_WITH_TIMEOUT(devices.count() > 0, 15000);
        for (const auto &device : session.devices())
        {
            QVERIFY(!device.id.isEmpty());
            QVERIFY(!device.name.isEmpty());
            QVERIFY(!device.kind.isEmpty());
        }
        QVERIFY(session.startAudioTest(false));
        QTRY_COMPARE(session.audioState(), Preview::Running);
        session.stopAudioTest();
        QTRY_COMPARE(session.audioState(), Preview::Stopped);
    }

    void cameraOutputPreservesFractionalRatesAndAllowsHighFrameRates()
    {
        const zjdesk::CameraMode native{{1920, 1080}, 60000, 1001, {}, false};
        const auto high = zjdesk::cameraOutputCaps(native, {native.size, 60}, "RGB");
        QVERIFY(high.contains("framerate=60000/1001"));
        QVERIFY(high.contains("width=1920,height=1080"));
        const auto lower = zjdesk::cameraOutputCaps(native, {native.size, 24}, "I420");
        QVERIFY(lower.contains("framerate=24/1"));
        QVERIFY(lower.contains("format=I420"));
        const zjdesk::CameraMode fast{{1280, 720}, 120, 1, {}, false};
        QVERIFY(zjdesk::cameraOutputCaps(fast, {fast.size, 120}, "RGB").contains("framerate=120/1"));
    }

    void cameraPreviewMeasuresSpeedAndAdaptsWithoutLosingClarity()
    {
        if (!qEnvironmentVariableIsSet("ZJDESK_CAMERA_TEST"))
            QSKIP("Physical camera test requires ZJDESK_CAMERA_TEST=1");
        zjdesk::SessionCoordinator session;
        QSignalSpy devices(&session, &zjdesk::SessionCoordinator::devicesChanged);
        session.refreshDevices();
        QTRY_VERIFY_WITH_TIMEOUT(!devices.isEmpty(), 15000);
        QString camera;
        zjdesk::CameraMode native;
        for (const auto &device : session.devices())
            if (camera.isEmpty() && device.kind == "Video/Source")
            { camera = device.id; native = device.maximumMode; }
        QVERIFY2(!camera.isEmpty(), "No camera was enumerated");
        QImage latest;
        connect(&session, &zjdesk::SessionCoordinator::previewFrame, this,
            [&latest](const QImage &image) { latest = image; });
        QVERIFY(session.startPreview(camera));
        QTRY_VERIFY_WITH_TIMEOUT(session.previewState() == Preview::Running
            || session.previewState() == Preview::Failed, 15000);
        QVERIFY2(session.previewState() == Preview::Running, qPrintable(session.previewDetail()));
        QTRY_VERIFY_WITH_TIMEOUT(session.previewStats().captureFps > 0, 5000);
        QTest::qWait(6000);
        const auto measured = session.previewStats();
        qInfo() << "Camera target/capture/delivery fps:" << measured.targetFps
                << measured.captureFps << measured.deliveryFps;
        QCOMPARE(latest.size(), native.size);
        QVERIFY(measured.captureFps >= measured.targetFps * 0.85);
        QVERIFY(measured.deliveryFps >= measured.targetFps * 0.85);
        if (measured.targetFps > 15)
        {
            // Block only the consumer; the worker must detect sustained delivery pressure.
            QThread::msleep(3500);
            QTRY_VERIFY_WITH_TIMEOUT(session.previewStats().targetFps < measured.targetFps, 5000);
            QTRY_COMPARE(latest.size(), native.size);
            QTRY_VERIFY_WITH_TIMEOUT(session.previewStats().captureFps > 0, 5000);
            qInfo() << "Camera adapted target fps:" << session.previewStats().targetFps;
        }
        session.stopPreview();
        QTRY_COMPARE(session.previewState(), Preview::Stopped);
    }

    void cameraConferencePreservesNativeResolution()
    {
        if (!qEnvironmentVariableIsSet("ZJDESK_CAMERA_TEST"))
            QSKIP("Physical camera test requires ZJDESK_CAMERA_TEST=1");
        using CS = zjdesk::SessionCoordinator::ConferenceState;
        zjdesk::SessionCoordinator alice, bob;
        QSignalSpy devices(&alice, &zjdesk::SessionCoordinator::devicesChanged);
        alice.refreshDevices();
        QTRY_VERIFY_WITH_TIMEOUT(!devices.isEmpty(), 15000);
        QString camera;
        QSize expected;
        for (const auto &device : alice.devices())
            if (camera.isEmpty() && device.kind == "Video/Source")
            {
                camera = device.name;
                expected = device.maximumMode.size;
            }
        QVERIFY2(!camera.isEmpty(), "No camera was enumerated");
        QVERIFY(alice.setConferenceDevices({camera, "test", "test"}));
        QVERIFY(bob.setConferenceDevices({"test", "test", "test"}));
        zjdesk::RoomServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        const QUrl url(QString("ws://127.0.0.1:%1").arg(server.port()));
        QVERIFY(alice.join(url, "camera-quality", "Alice", zjdesk::SessionCoordinator::RoomType::Meeting));
        QVERIFY(bob.join(url, "camera-quality", "Bob", zjdesk::SessionCoordinator::RoomType::Meeting));
        QTRY_COMPARE(alice.memberCount(), 2);
        QSignalSpy frames(&bob, &zjdesk::SessionCoordinator::conferenceRemoteFrame);
        QVERIFY(alice.startConference());
        QTRY_COMPARE(bob.conferenceState(), CS::Incoming);
        QVERIFY(bob.acceptConference());
        QTRY_VERIFY_WITH_TIMEOUT(alice.conferenceState() == CS::Running
            || alice.conferenceState() == CS::Failed, 20000);
        QVERIFY2(alice.conferenceState() == CS::Running, qPrintable(alice.conferenceDetail()));
        QTRY_VERIFY_WITH_TIMEOUT(!frames.isEmpty(), 15000);
        QCOMPARE(qvariant_cast<QImage>(frames.last().at(0)).size(), expected);
        qInfo() << "Received camera over local WebRTC:" << expected;
        alice.stopConference();
        QTRY_COMPARE(bob.conferenceState(), CS::Idle);
        QTRY_VERIFY(!alice.conferenceDevicesBusy() && !bob.conferenceDevicesBusy());
    }

    void cameraReleasesDevice()
    {
        if (!qEnvironmentVariableIsSet("ZJDESK_CAMERA_TEST"))
            QSKIP("Physical camera test requires ZJDESK_CAMERA_TEST=1");
        zjdesk::SessionCoordinator session;
        QSignalSpy devices(&session, &zjdesk::SessionCoordinator::devicesChanged);
        session.refreshDevices();
        QTRY_VERIFY_WITH_TIMEOUT(devices.count() > 0, 15000);
        QString camera;
        QSize expectedSize;
        for (const auto &device : session.devices())
        {
            qInfo().noquote() << device.kind << device.name;
            if (camera.isEmpty() && device.kind.contains("Video/Source"))
            {
                camera = device.id;
                expectedSize = device.maximumMode.size;
                qInfo().noquote() << "Maximum camera mode:" << device.maximumMode.description()
                                 << device.maximumMode.caps;
            }
        }
        QVERIFY2(!camera.isEmpty(), "No camera was enumerated");
        QSignalSpy frames(&session, &zjdesk::SessionCoordinator::previewFrame);
        for (int i = 0; i < 3; ++i)
        {
            QVERIFY(session.startPreview(camera));
            QTRY_VERIFY_WITH_TIMEOUT(session.previewState() == Preview::Running
                || session.previewState() == Preview::Failed, 15000);
            QVERIFY2(session.previewState() == Preview::Running, qPrintable(session.previewDetail()));
            QTRY_VERIFY(!frames.isEmpty());
            QTRY_VERIFY(session.previewStats().capturedFrames >= 3);
            const auto image = qvariant_cast<QImage>(frames.last().at(0));
            QCOMPARE(image.size(), expectedSize);
            qInfo().noquote() << session.previewDetail();
            qInfo() << "Camera cycle" << i + 1 << "captured" << session.previewStats().capturedFrames;
            session.stopPreview();
            QTRY_COMPARE(session.previewState(), Preview::Stopped);
            frames.clear();
        }
    }
};

QTEST_GUILESS_MAIN(MediaTests)
#include "tst_media.moc"
