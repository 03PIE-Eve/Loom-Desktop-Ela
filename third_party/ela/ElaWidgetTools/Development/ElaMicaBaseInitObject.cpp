#include "ElaMicaBaseInitObject.h"

#include "ElaExponentialBlur.h"

void ElaMicaBaseInitObject::prepare(QImage image)
{
    image = image.scaled(QSize(1920, 1080), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    const auto blurImage = ElaExponentialBlur::doExponentialBlurImage(image, 500);
    QImage lightImage = blurImage;
    QImage darkImage = blurImage;
    QColor lightMixColor = QColor(0xF3, 0xF3, 0xF3);
    lightMixColor = lightMixColor.toHsv();
    QColor darkMixColor = QColor(0x20, 0x20, 0x20);
    darkMixColor = darkMixColor.toHsv();
    QColor originColor;
    QColor lightColor;
    QColor darkColor;
    int h, s, v;
    for (int y = 0; y < blurImage.height(); y++)
    {
        const auto line = reinterpret_cast<const QRgb*>(blurImage.constScanLine(y));
        for (int x = 0; x < blurImage.width(); x++)
        {
            originColor = QColor(line[x]);
            originColor = originColor.toHsv();
            h = originColor.hsvHue();
            s = originColor.hsvSaturation();
            v = originColor.value();
            if (s / 20 > 11)
            {
                lightColor.setHsv(h, (s / 20 + 11) / 2, 250);
            }
            else
            {
                lightColor.setHsv(h, 11, 250);
            }
            lightColor = lightColor.toRgb();
            if (v / 1.1 > 40)
            {
                darkColor.setHsv(h, s / 2, (v / 1.1 + 40) / 2);
            }
            else
            {
                darkColor.setHsv(h, s / 2, 40);
            }
            darkColor = darkColor.toRgb();
            lightImage.setPixel(x, y, qRgb(lightColor.red(), lightColor.green(), lightColor.blue()));
            darkImage.setPixel(x, y, qRgb(darkColor.red(), darkColor.green(), darkColor.blue()));
        }
    }
    Q_EMIT initFinished(lightImage, darkImage);
}
