#include "ElaExponentialBlur.h"

#include <QPainter>
#include <QPixmap>

#include "ElaExponentialBlurPrivate.h"
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
#include <cmath>
#endif
ELA_SINGLETON_CPP(ElaExponentialBlur)
ElaExponentialBlur::ElaExponentialBlur(QObject* parent)
    : QObject{parent}, d_ptr(new ElaExponentialBlurPrivate())
{
    Q_D(ElaExponentialBlur);
    d->q_ptr = this;
}

ElaExponentialBlur::~ElaExponentialBlur()
{
}

QPixmap ElaExponentialBlur::doExponentialBlur(QImage img, const quint16& blurRadius)
{
    return QPixmap::fromImage(doExponentialBlurImage(img, blurRadius));
}

QImage ElaExponentialBlur::doExponentialBlurImage(QImage img, const quint16& blurRadius)
{
    QImage shadowImage = img.convertToFormat(QImage::Format_ARGB32);
    if (!shadowImage.isNull())
        ElaExponentialBlurPrivate::_drawExponentialBlur(shadowImage, blurRadius);
    return shadowImage;
}
