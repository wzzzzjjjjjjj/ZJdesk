#pragma once

#include <QSize>
#include <array>

namespace zjdesk
{
// Sample the incoming I420 luma plane before VP9 commits a large reference frame.
class WanSceneChange
{
public:
    explicit WanSceneChange(bool mobile = false) : mobile_(mobile) {}
    int normalFloor() const { return mobile_ ? 12 : 2; }
    int quantizerFloor(const uchar *luma, int stride, QSize size, qint64 nowMs)
    {
        int changed = 0;
        for (int y = 0; y < Rows; ++y)
        {
            const auto *line = luma + ((2 * y + 1) * size.height() / (2 * Rows)) * stride;
            for (int x = 0; x < Columns; ++x)
            {
                auto &previous = samples_[y * Columns + x];
                const auto value = line[(2 * x + 1) * size.width() / (2 * Columns)];
                if (qAbs(int(value) - previous) >= 24)
                    ++changed;
                previous = value;
            }
        }
        if (size != previousSize_)
            transitionMs_ = lastChangeMs_ = -1;
        else if (changed >= Columns * Rows / 8)
        {
            if (lastChangeMs_ < 0 || nowMs - lastChangeMs_ >= 250)
                transitionMs_ = nowMs;
            lastChangeMs_ = nowMs;
        }
        previousSize_ = size;
        // Spread refinement across time, even on low-fps profiles. Continuous motion
        // must not pin the encoder at the coarsest quantizer.
        if (transitionMs_ < 0 || nowMs - transitionMs_ >= 1500)
            return normalFloor();
        const int elapsed = int(nowMs - transitionMs_);
        return mobile_ ? qMax(normalFloor(), 56 - elapsed * 30 / 1000)
                       : qMax(normalFloor(), 44 - elapsed * 60 / 1000);
    }

private:
    bool mobile_;
    static constexpr int Columns = 64;
    static constexpr int Rows = 36;
    std::array<uchar, Columns * Rows> samples_{};
    QSize previousSize_;
    qint64 transitionMs_ = -1;
    qint64 lastChangeMs_ = -1;
};
} // namespace zjdesk
