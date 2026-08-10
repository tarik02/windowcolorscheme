// SPDX-License-Identifier: MIT
#include "colorutils.h"

#include <QTest>

#include <array>

using namespace WindowColorScheme;

class ColorUtilsTest : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void dominantColorUsesLargestQuantizedBucket()
    {
        const std::array<unsigned char, 24> pixels = {
            180, 48, 70, 255,
            182, 50, 68, 255,
            179, 49, 71, 255,
            10, 20, 30, 255,
            10, 20, 30, 255,
            255, 255, 255, 0,
        };
        const QColor color = dominantColor(pixels.data(), pixels.size() / 4);
        QVERIFY(color.red() >= 179 && color.red() <= 182);
        QVERIFY(color.green() >= 48 && color.green() <= 50);
        QVERIFY(color.blue() >= 68 && color.blue() <= 71);
    }

    void foregroundHasUsefulContrast()
    {
        QCOMPARE(contrastingForeground(QColor(20, 20, 20)), QColor(Qt::white));
        QCOMPARE(contrastingForeground(QColor(240, 220, 20)), QColor(Qt::black));
    }

    void inactiveForegroundIsSubduedTowardBackground()
    {
        const QColor darkBackground(32, 35, 38);
        const QColor darkInactive = inactiveForeground(darkBackground);
        QVERIFY(darkInactive.red() > darkBackground.red());
        QVERIFY(darkInactive.red() < 255);

        const QColor lightBackground(240, 220, 20);
        const QColor lightInactive = inactiveForeground(lightBackground);
        QVERIFY(lightInactive.red() > 0);
        QVERIFY(lightInactive.red() < lightBackground.red());
    }

    void closenessUsesPerChannelTolerance()
    {
        QVERIFY(colorsAreClose(QColor(100, 100, 100), QColor(106, 95, 101)));
        QVERIFY(!colorsAreClose(QColor(100, 100, 100), QColor(107, 100, 100)));
    }
};

QTEST_GUILESS_MAIN(ColorUtilsTest)
#include "colorutils_test.moc"
