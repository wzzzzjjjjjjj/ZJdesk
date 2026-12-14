#include "video_surface.h"
#include "annotation_layer.h"
#include <QPainter>
#include <QPainterPath>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QKeyEvent>
#include <QFocusEvent>
#include <QCursor>
#include <QPushButton>

VideoSurface::VideoSurface(QWidget *parent) : QOpenGLWidget(parent)
{
    setMinimumSize(320, 220);
    motionTimer_.setSingleShot(true);
    motionTimer_.setInterval(8);
    motionTimer_.setTimerType(Qt::PreciseTimer);
    connect(&motionTimer_, &QTimer::timeout, this, &VideoSurface::flushMotion);
    connect(this, &QOpenGLWidget::frameSwapped, this, [this] {
        if (!awaitingSwap_)
            return;
        awaitingSwap_ = false;
        ++presentedFrames_;
        lastPresentedFrameId_ = awaitingFrameId_;
        const auto swappedNs = zjdesk::FrameTiming::nowNs();
        receiveToSwap_.record((swappedNs - awaitingReceivedNs_) / 1e6);
        if (presentationActive_ && presentationClock_.isValid())
        {
            const double gapMs = presentationClock_.nsecsElapsed() / 1000000.0;
            presentationGapMaxMs_ = qMax(presentationGapMaxMs_, gapMs);
            presentationGaps_.record(gapMs);
        }
        if (presentationActive_)
            presentationClock_.restart();
        emit framePresented(lastPresentedFrameId_, swappedNs);
    });
}

void VideoSurface::setExpandable(bool enabled)
{
    if (enabled && !expandButton_)
    {
        expandButton_ = new QPushButton(this);
        expandButton_->setObjectName("expandFrameButton");
        expandButton_->setFixedSize(64, 28);
        expandButton_->setStyleSheet("QPushButton { color: white; background: #23394d; "
            "border: 1px solid #627689; border-radius: 6px; padding: 0; }");
        connect(expandButton_, &QPushButton::clicked, this, &VideoSurface::expandRequested);
    }
    if (expandButton_)
    {
        expandButton_->setVisible(enabled);
        expandButton_->move(width() - expandButton_->width() - 8, 8);
        setExpanded(expanded_);
    }
}

void VideoSurface::setExpanded(bool expanded)
{
    expanded_ = expanded;
    if (expandButton_)
    {
        expandButton_->setText(expanded ? QStringLiteral("缩小") : QStringLiteral("放大"));
        expandButton_->setToolTip(expanded ? QStringLiteral("恢复原布局（Esc）") : QStringLiteral("放大此画面"));
    }
}

void VideoSurface::resizeEvent(QResizeEvent *event)
{
    QOpenGLWidget::resizeEvent(event);
    updateAnnotationGeometry();
    if (expandButton_)
        expandButton_->move(width() - expandButton_->width() - 8, 8);
}

zjdesk::VideoPresentationStats VideoSurface::presentationStatistics() const
{
    return {presentationGaps_.summary(), receiveToPaint_.summary(), paintTiming_.summary(),
        receiveToSwap_.summary(), supersededFrames_, lastPresentedFrameId_};
}

double VideoSurface::takePresentationGapMaxMs()
{
    const double result = presentationGapMaxMs_;
    presentationGapMaxMs_ = -1;
    return result;
}

void VideoSurface::setPresentationActive(bool active)
{
    if (presentationActive_ == active)
        return;
    presentationActive_ = active;
    presentationClock_.invalidate();
}

void VideoSurface::setParticipant(const QString &name, const QString &caption)
{
    name_ = name;
    caption_ = caption;
    update();
}

void VideoSurface::paintGL()
{
    const auto paintStartedNs = zjdesk::FrameTiming::nowNs();
    const bool showFrame = !frame_.isNull() && !(participantTile_ && frameHidden_);
    const bool paintingNewFrame = pendingFrame_ && showFrame;
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    if (participantTile_)
    {
        painter.fillRect(rect(), QColor("#ffffff"));
        QPainterPath clip;
        clip.addRoundedRect(QRectF(rect()).adjusted(1, 1, -1, -1), 12, 12);
        painter.setClipPath(clip);
    }
    if (showFrame)
    {
        if (pendingFrame_)
        {
            awaitingSwap_ = true;
            awaitingReceivedNs_ = receivedNs_;
            awaitingFrameId_ = frameId_;
            receiveToPaint_.record((paintStartedNs - receivedNs_) / 1e6);
            pendingFrame_ = false;
        }
        painter.fillRect(rect(), Qt::black);
        const auto size = frame_.size().scaled(this->size(), Qt::KeepAspectRatio);
        const QRect target((width() - size.width()) / 2, (height() - size.height()) / 2,
                           size.width(), size.height());
        painter.drawImage(target, frame_);
        if (controlEnabled_ && hasRemoteCursor() && !localPointerVisible_)
        {
            const double scale = double(target.width()) / remoteCursor_.screenSize.width();
            const QPointF position(target.x() + remoteCursor_.position.x() * (target.width() - 1),
                target.y() + remoteCursor_.position.y() * (target.height() - 1));
            painter.save();
            painter.setClipRect(target);
            painter.drawImage(QRectF(position - remoteCursor_.hotspot * scale,
                remoteCursor_.image.size() * scale), remoteCursor_.image);
            painter.restore();
        }
        painter.setPen(Qt::white);
        if (participantTile_)
        {
            const QRect captionRect(12, height() - 34, width() - 24, 24);
            QLinearGradient shade(0, height() - 52, 0, height());
            shade.setColorAt(0, Qt::transparent);
            shade.setColorAt(1, QColor(9, 21, 35, 210));
            painter.fillRect(QRect(0, height() - 52, width(), 52), shade);
            painter.drawText(captionRect, Qt::AlignLeft | Qt::AlignVCenter,
                painter.fontMetrics().elidedText(frameCaption_, Qt::ElideRight, captionRect.width()));
        }
        else
            painter.drawText(QRect(16, 12, width() - 32, 24), Qt::AlignLeft, frameCaption_);
        painter.end();
        if (paintingNewFrame)
            paintTiming_.record((zjdesk::FrameTiming::nowNs() - paintStartedNs) / 1e6);
        return;
    }
    if (participantTile_)
    {
        painter.fillRect(rect(), QColor("#eef3f6"));
        const qreal radius = qMin(30.0, height() / 5.0);
        const QPointF center(width() / 2.0, height() / 2.0 - 17);
        painter.setPen(Qt::NoPen);
        painter.setBrush(QColor("#d2e9e7"));
        painter.drawEllipse(center, radius, radius);
        auto font = painter.font();
        font.setPixelSize(int(radius));
        font.setBold(true);
        painter.setFont(font);
        painter.setPen(QColor("#197e7d"));
        painter.drawText(QRectF(center.x() - radius, center.y() - radius, radius * 2, radius * 2),
            Qt::AlignCenter, name_.trimmed().left(1).toUpper());
        font.setPointSize(10);
        painter.setFont(font);
        const QRect nameRect(12, int(center.y() + radius) + 6, width() - 24, 22);
        painter.setPen(QColor("#24364e"));
        painter.drawText(nameRect, Qt::AlignCenter,
            painter.fontMetrics().elidedText(name_, Qt::ElideRight, nameRect.width()));
        font.setPointSize(8);
        font.setBold(false);
        painter.setFont(font);
        painter.setPen(QColor("#718397"));
        painter.drawText(nameRect.translated(0, 22), Qt::AlignCenter,
            painter.fontMetrics().elidedText(caption_, Qt::ElideRight, nameRect.width()));
        return;
    }
    QLinearGradient background(0, 0, 0, height());
    background.setColorAt(0, QColor("#122b40"));
    background.setColorAt(0.68, QColor("#174253"));
    background.setColorAt(1, QColor("#277073"));
    painter.fillRect(rect(), background);
    // 仅在等待画面绘制远山，使用归一化坐标适配预览区比例。
    painter.save();
    painter.scale(width(), height());
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor("#245766"));
    painter.drawPolygon(QPolygonF{{0, .60}, {.09, .68}, {.14, .65}, {.29, .79}, {.44, .86},
        {.64, .79}, {.75, .68}, {.81, .72}, {.94, .55}, {1, .59}, {1, 1}, {0, 1}});
    painter.setBrush(QColor("#1b4657"));
    painter.drawPolygon(QPolygonF{{0, .71}, {.07, .75}, {.16, .73}, {.29, .85}, {.47, .92},
        {.61, .87}, {.76, .83}, {.88, .70}, {.93, .71}, {1, .65}, {1, 1}, {0, 1}});
    painter.setBrush(QColor("#14384b"));
    painter.drawPolygon(QPolygonF{{0, .82}, {.18, .88}, {.26, .87}, {.43, .96}, {.65, .94},
        {.82, .89}, {.93, .81}, {1, .79}, {1, 1}, {0, 1}});
    painter.restore();
    const bool compact = height() < 240;
    const QPointF center(width() / 2.0, height() / 2.0 - (compact ? 32 : 38));
    const qreal radius = compact ? qMin(30.0, height() / 6.0) : 52;
    QRadialGradient glow(center, radius * 4);
    glow.setColorAt(0, QColor(73, 216, 187, 54));
    glow.setColorAt(1, QColor(73, 174, 157, 0));
    painter.fillRect(rect(), glow);
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(QColor(141, 223, 210, 34), 1));
    painter.drawEllipse(center, radius * 1.48, radius * 1.48);
    painter.save();
    painter.translate(center);
    painter.scale(radius / 52, radius / 52);
    painter.setPen(QPen(QColor("#a1eee1"), 2.5, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.setBrush(QColor("#163c50"));
    painter.drawRoundedRect(QRectF(-40, -29, 72, 47), 6, 6);
    painter.drawLine(QPointF(-4, 19), QPointF(-4, 29));
    painter.drawLine(QPointF(-19, 29), QPointF(11, 29));
    painter.setBrush(QColor("#64ddc8"));
    painter.setPen(QPen(QColor("#163c50"), 2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter.drawPolygon(QPolygonF{{12, 0}, {44, 13}, {32, 17}, {41, 29}, {34, 34}, {25, 22}, {19, 33}});
    painter.setPen(Qt::NoPen);
    painter.drawEllipse(QPointF(55, -54), 3, 3);
    painter.restore();
    auto font = painter.font();
    font.setPointSize(compact ? 11 : 14);
    font.setWeight(QFont::DemiBold);
    painter.setFont(font);
    painter.setPen(QColor("#e3f2f4"));
    const QRect titleRect(24, int(center.y() + radius) + 12, width() - 48, 28);
    painter.drawText(titleRect, Qt::AlignCenter,
        painter.fontMetrics().elidedText(name_, Qt::ElideRight, titleRect.width()));
    font.setPointSize(9);
    font.setBold(false);
    painter.setFont(font);
    painter.setPen(QColor("#b7d2db"));
    painter.drawText(QRect(24, titleRect.bottom() + 6, width() - 48, compact ? 32 : 44),
                     Qt::AlignHCenter | Qt::TextWordWrap, caption_);
}

void VideoSurface::setFrame(const QImage &frame)
{
    const bool hadFrame = !frame_.isNull();
    const bool sizeChanged = frame_.size() != frame.size();
    if (!frame.isNull())
    {
        supersededFrames_ += pendingFrame_;
        receivedNs_ = zjdesk::FrameTiming::nowNs();
        ++frameId_;
    }
    frame_ = frame;
    pendingFrame_ = !frame.isNull();
    if (frame.isNull())
    {
        awaitingSwap_ = false;
        presentationClock_.invalidate();
        presentationGapMaxMs_ = -1;
        presentationGaps_ = {};
        receiveToPaint_ = {};
        paintTiming_ = {};
        receiveToSwap_ = {};
        receivedNs_ = awaitingReceivedNs_ = 0;
        frameId_ = awaitingFrameId_ = lastPresentedFrameId_ = supersededFrames_ = 0;
        motionTimer_.stop();
        pendingMotion_ = {};
        remoteCursor_ = {};
        localPointerVisible_ = false;
        if (hadFrame && controlEnabled_)
        {
            remoteButtons_ = Qt::NoButton;
            emit remoteInput({{"kind", "release"}});
        }
        unsetCursor();
    }
    else if (!hadFrame)
        updatePointerCursor(mapFromGlobal(QCursor::pos()));
    else if (sizeChanged)
        updatePointerCursor(pointerPosition_);
    updateAnnotationGeometry();
    if (hadFrame != !frame.isNull()) emit frameAvailabilityChanged();
    update();
}

AnnotationLayer *VideoSurface::annotationLayer()
{
    if (!annotationLayer_)
    {
        annotationLayer_ = new AnnotationLayer(this);
        updateAnnotationGeometry();
    }
    return annotationLayer_;
}

void VideoSurface::updateAnnotationGeometry()
{
    if (!annotationLayer_) return;
    const auto size = frame_.size().scaled(this->size(), Qt::KeepAspectRatio);
    annotationLayer_->setGeometry((width() - size.width()) / 2, (height() - size.height()) / 2, size.width(), size.height());
    annotationLayer_->setVisible(!frame_.isNull());
    if (expandButton_) expandButton_->raise();
}

void VideoSurface::setControlEnabled(bool enabled)
{
    if (!enabled)
    {
        motionTimer_.stop();
        pendingMotion_ = {};
        remoteCursor_ = {};
        remoteButtons_ = Qt::NoButton;
        if (controlEnabled_)
            emit remoteInput({{"kind", "release"}});
    }
    controlEnabled_ = enabled;
    setMouseTracking(enabled);
    setFocusPolicy(enabled ? Qt::StrongFocus : Qt::NoFocus);
    updatePointerCursor(mapFromGlobal(QCursor::pos()));
}

void VideoSurface::setRemoteCursor(const zjdesk::RemoteCursor &cursor)
{
    if (remoteCursor_.image.cacheKey() != cursor.image.cacheKey() || remoteCursor_.hotspot != cursor.hotspot)
        localCursor_ = QCursor();
    remoteCursor_ = cursor;
    updatePointerCursor(pointerPosition_);
    update();
}

void VideoSurface::flushMotion()
{
    motionTimer_.stop();
    const auto input = pendingMotion_;
    pendingMotion_ = {};
    if (!input.isEmpty())
        emit remoteInput(input);
}

void VideoSurface::updatePointerCursor(const QPointF &position)
{
    pointerPosition_ = position;
    QJsonObject input;
    const bool inside = pointerInput(position, input);
    const bool local = inside && hasRemoteCursor() && !remoteCursor_.screenSize.isEmpty();
    if (localPointerVisible_ != local)
    {
        localPointerVisible_ = local;
        update();
    }
    if (local)
    {
        // The OS moves this cursor immediately; host messages supply its shape,
        // without making pointer feedback wait for a network round trip or video paint.
        const auto target = frame_.size().scaled(size(), Qt::KeepAspectRatio);
        // Bound native cursor allocation even when a peer reports a tiny screen.
        const double scale = qMin(double(target.width()) / remoteCursor_.screenSize.width(),
            128.0 / qMax(remoteCursor_.image.width(), remoteCursor_.image.height()));
        const QSize cursorSize(qMax(1, qRound(remoteCursor_.image.width() * scale)),
            qMax(1, qRound(remoteCursor_.image.height() * scale)));
        const QPoint hotspot(qBound(0, qRound(remoteCursor_.hotspot.x() * scale), cursorSize.width() - 1),
            qBound(0, qRound(remoteCursor_.hotspot.y() * scale), cursorSize.height() - 1));
        if (localCursor_.pixmap().isNull() || localCursorSerial_ != remoteCursor_.serial
            || localCursor_.pixmap().size() != cursorSize || localCursor_.hotSpot() != hotspot)
        {
            const auto image = remoteCursor_.image.scaled(cursorSize, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
            localCursor_ = QCursor(QPixmap::fromImage(image), hotspot.x(), hotspot.y());
            localCursorSerial_ = remoteCursor_.serial;
        }
        setCursor(localCursor_);
    }
    else if (inside)
        setCursor(Qt::BlankCursor);
    else
        unsetCursor();
}

bool VideoSurface::pointerInput(const QPointF &position, QJsonObject &input) const
{
    if (!controlEnabled_ || frame_.isNull())
        return false;
    const auto size = frame_.size().scaled(this->size(), Qt::KeepAspectRatio);
    const QRectF target((width() - size.width()) / 2.0, (height() - size.height()) / 2.0,
                        size.width(), size.height());
    if (!target.contains(position))
        return false;
    input.insert("x", (position.x() - target.x()) / target.width());
    input.insert("y", (position.y() - target.y()) / target.height());
    return true;
}

void VideoSurface::mouseMoveEvent(QMouseEvent *event)
{
    updatePointerCursor(event->position());
    QJsonObject input{{"kind", "move"}};
    if (pointerInput(event->position(), input))
    {
        pendingMotion_ = input;
        if (!motionTimer_.isActive())
            motionTimer_.start();
    }
}

void VideoSurface::mousePressEvent(QMouseEvent *event)
{
    QJsonObject input{{"kind", "button"}, {"button", int(event->button())}, {"pressed", true}};
    if (pointerInput(event->position(), input))
    {
        setFocus(Qt::MouseFocusReason);
        flushMotion();
        remoteButtons_ |= event->button();
        emit remoteInput(input);
        event->accept();
    }
}

void VideoSurface::mouseReleaseEvent(QMouseEvent *event)
{
    QJsonObject input{{"kind", "button"}, {"button", int(event->button())}, {"pressed", false}};
    if (!remoteButtons_.testFlag(event->button()))
        return;
    flushMotion();
    remoteButtons_ &= ~event->button();
    if (pointerInput(event->position(), input))
        emit remoteInput(input);
    else if (controlEnabled_)
    {
        remoteButtons_ = Qt::NoButton;
        emit remoteInput({{"kind", "release"}});
    }
}

void VideoSurface::wheelEvent(QWheelEvent *event)
{
    const int steps = qBound(-10, event->angleDelta().y() / 120, 10);
    QJsonObject input{{"kind", "wheel"}, {"steps", steps}};
    if (steps && pointerInput(event->position(), input))
    {
        flushMotion();
        emit remoteInput(input);
        event->accept();
    }
}

bool VideoSurface::event(QEvent *event)
{
    if (event->type() == QEvent::Leave)
        updatePointerCursor(QPointF(-1, -1));
    else if (event->type() == QEvent::Resize)
        updatePointerCursor(pointerPosition_);
    if (controlEnabled_ && hasFocus()
        && (event->type() == QEvent::KeyPress || event->type() == QEvent::KeyRelease))
    {
        auto *keyEvent = static_cast<QKeyEvent *>(event);
        if (keyEvent->key() == Qt::Key_Tab || keyEvent->key() == Qt::Key_Backtab)
        {
            if (event->type() == QEvent::KeyPress)
                keyPressEvent(keyEvent);
            else
                keyReleaseEvent(keyEvent);
            return true;
        }
    }
    return QOpenGLWidget::event(event);
}

void VideoSurface::keyPressEvent(QKeyEvent *event)
{
    if (controlEnabled_)
    {
        flushMotion();
        emit remoteInput({{"kind", "key"}, {"key", event->key()}, {"pressed", true}});
        event->accept();
    }
    else
        QOpenGLWidget::keyPressEvent(event);
}

void VideoSurface::keyReleaseEvent(QKeyEvent *event)
{
    if (controlEnabled_ && !event->isAutoRepeat())
    {
        flushMotion();
        emit remoteInput({{"kind", "key"}, {"key", event->key()}, {"pressed", false}});
        event->accept();
    }
    else
        QOpenGLWidget::keyReleaseEvent(event);
}

void VideoSurface::focusOutEvent(QFocusEvent *event)
{
    if (controlEnabled_)
    {
        motionTimer_.stop();
        pendingMotion_ = {};
        remoteButtons_ = Qt::NoButton;
        emit remoteInput({{"kind", "release"}});
    }
    QOpenGLWidget::focusOutEvent(event);
}
