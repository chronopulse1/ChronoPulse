#include "SoundScopeWidget.h"

#include <QPaintEvent>
#include <QPainter>

SoundScopeWidget::SoundScopeWidget(QWidget *parent)
    : QWidget(parent)
{
}

void SoundScopeWidget::CreateImage()
{
    const QSize imageSize = size();

    if (imageSize.isEmpty()) {
        image_ = QImage();
        update();
        return;
    }

    image_ = QImage(imageSize, QImage::Format_ARGB32);

    // QImage's newly allocated pixels are otherwise uninitialized. Fill them so
    // an early paint event cannot display arbitrary memory before the renderer
    // applies its configured background.
    image_.fill(Qt::black);
    update();
}

QImage *SoundScopeWidget::GetImage() noexcept
{
    return image_.isNull() ? nullptr : &image_;
}

const QImage *SoundScopeWidget::GetImage() const noexcept
{
    return image_.isNull() ? nullptr : &image_;
}

void SoundScopeWidget::DrawImage()
{
    update();
}

void SoundScopeWidget::paintEvent(QPaintEvent *event)
{
    Q_UNUSED(event);

    QPainter painter(this);

    // paintEvent() can run during construction, layout changes, or before
    // CreateImage(). Never dereference an absent image.
    if (image_.isNull()) {
        return;
    }

    painter.drawImage(rect(), image_);
}
