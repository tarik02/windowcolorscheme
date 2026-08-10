// SPDX-License-Identifier: MIT
#include "colorutils.h"

#include <QHash>

#include <algorithm>
#include <cmath>

namespace WindowColorScheme
{
namespace
{

struct Bucket
{
    int count = 0;
    int red = 0;
    int green = 0;
    int blue = 0;
};

double linearChannel(double channel)
{
    channel /= 255.0;
    return channel <= 0.04045 ? channel / 12.92 : std::pow((channel + 0.055) / 1.055, 2.4);
}

double relativeLuminance(const QColor &color)
{
    return 0.2126 * linearChannel(color.red())
        + 0.7152 * linearChannel(color.green())
        + 0.0722 * linearChannel(color.blue());
}

}

QColor dominantColor(const unsigned char *rgba, std::size_t pixelCount)
{
    if (!rgba || pixelCount == 0) {
        return {};
    }

    QHash<quint16, Bucket> buckets;
    buckets.reserve(std::min<std::size_t>(pixelCount, 4096));

    for (std::size_t index = 0; index < pixelCount; ++index) {
        const auto *pixel = rgba + index * 4;
        if (pixel[3] < 128) {
            continue;
        }

        // Five bits per channel absorb small gradients and antialiasing while
        // retaining enough precision for titlebar colors.
        const quint16 key = quint16((pixel[0] >> 3) << 10)
            | quint16((pixel[1] >> 3) << 5)
            | quint16(pixel[2] >> 3);
        auto &bucket = buckets[key];
        ++bucket.count;
        bucket.red += pixel[0];
        bucket.green += pixel[1];
        bucket.blue += pixel[2];
    }

    const Bucket *best = nullptr;
    for (auto iterator = buckets.cbegin(); iterator != buckets.cend(); ++iterator) {
        if (!best || iterator->count > best->count) {
            best = &iterator.value();
        }
    }

    if (!best || best->count == 0) {
        return {};
    }
    return QColor(best->red / best->count, best->green / best->count, best->blue / best->count);
}

QColor contrastingForeground(const QColor &background)
{
    const double luminance = relativeLuminance(background);
    const double whiteContrast = 1.05 / (luminance + 0.05);
    const double blackContrast = (luminance + 0.05) / 0.05;
    return whiteContrast >= blackContrast ? QColor(Qt::white) : QColor(Qt::black);
}

QColor inactiveForeground(const QColor &background)
{
    const QColor foreground = contrastingForeground(background);
    constexpr int foregroundWeight = 68;
    constexpr int backgroundWeight = 100 - foregroundWeight;
    return QColor(
        (foreground.red() * foregroundWeight + background.red() * backgroundWeight) / 100,
        (foreground.green() * foregroundWeight + background.green() * backgroundWeight) / 100,
        (foreground.blue() * foregroundWeight + background.blue() * backgroundWeight) / 100);
}

bool colorsAreClose(const QColor &left, const QColor &right, int tolerance)
{
    if (!left.isValid() || !right.isValid()) {
        return false;
    }
    return std::abs(left.red() - right.red()) <= tolerance
        && std::abs(left.green() - right.green()) <= tolerance
        && std::abs(left.blue() - right.blue()) <= tolerance;
}

}
