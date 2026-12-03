#ifndef SOUNDSCOPEWIDGET_H
#define SOUNDSCOPEWIDGET_H

#include <QImage>
#include <QWidget>

class QPaintEvent;

class SoundScopeWidget : public QWidget
{
    Q_OBJECT

public:
    explicit SoundScopeWidget(QWidget *parent = nullptr);

    void CreateImage();
    void DrawImage();

    // The widget owns this image. The returned address remains stable for the
    // lifetime of the widget, including across subsequent CreateImage() calls.
    // Returns nullptr until a valid, non-empty image has been created.
    QImage *GetImage() noexcept;
    const QImage *GetImage() const noexcept;

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    // Value ownership eliminates the raw-pointer leak and guarantees automatic
    // destruction with the widget. Assigning a new QImage replaces its shared
    // pixel storage without changing this member object's address.
    QImage image_;
};

#endif // SOUNDSCOPEWIDGET_H
