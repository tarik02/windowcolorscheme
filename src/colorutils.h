// SPDX-License-Identifier: MIT
#pragma once

#include <QColor>

#include <cstddef>

namespace WindowColorScheme
{

QColor dominantColor(const unsigned char *rgba, std::size_t pixelCount);
QColor contrastingForeground(const QColor &background);
QColor inactiveForeground(const QColor &background);
bool colorsAreClose(const QColor &left, const QColor &right, int tolerance = 6);

}
