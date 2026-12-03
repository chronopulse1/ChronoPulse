#ifndef LIMITEDPOPUPCOMBOBOX_H
#define LIMITEDPOPUPCOMBOBOX_H
#pragma once

#include <QAbstractItemView>
#include <QComboBox>
#include <QGuiApplication>
#include <QScreen>
#include <QScrollBar>
#include <QTimer>

class LimitedPopupComboBox final : public QComboBox
{
public:
    explicit LimitedPopupComboBox(QWidget *parent = nullptr)
        : QComboBox(parent)
    {
        setMaxVisibleItems(12);

        view()->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    }

protected:
    void showPopup() override
    {
        // Let Qt create and fully theme the normal popup first.
        QComboBox::showPopup();

        QTimer::singleShot(0, this, [this]()
                           {
                               QAbstractItemView *popupView = view();
                               if (!popupView)
                                   return;

                               QWidget *popupWindow = popupView->window();
                               if (!popupWindow)
                                   return;

                               const int visibleRows =
                                   qMin(maxVisibleItems(), count());

                               if (visibleRows <= 0)
                                   return;

                               int itemsHeight = 0;

                               for (int row = 0; row < visibleRows; ++row)
                               {
                                   int rowHeight = popupView->sizeHintForRow(row);

                                   if (rowHeight <= 0)
                                       rowHeight = popupView->fontMetrics().height() + 8;

                                   itemsHeight += rowHeight;
                               }

                               // Preserve space already used by the themed frame,
                               // margins and any other popup decorations.
                               const int popupDecorationHeight =
                                   qMax(0,
                                        popupWindow->height() -
                                            popupView->viewport()->height());

                               int desiredHeight =
                                   itemsHeight + popupDecorationHeight;

                               QScreen *screen =
                                   QGuiApplication::screenAt(
                                       mapToGlobal(rect().center()));

                               if (!screen)
                                   screen = QGuiApplication::primaryScreen();

                               if (!screen)
                                   return;

                               const QRect available =
                                   screen->availableGeometry().adjusted(
                                       8, 8, -8, -8);

                               desiredHeight =
                                   qMin(desiredHeight, available.height());

                               QRect popupGeometry = popupWindow->geometry();
                               popupGeometry.setHeight(desiredHeight);

                               // Keep the popup completely inside the usable screen.
                               const int maximumTop =
                                   available.bottom() -
                                   popupGeometry.height() + 1;

                               popupGeometry.moveTop(
                                   qBound(available.top(),
                                          popupGeometry.top(),
                                          maximumTop));

                               popupWindow->setGeometry(popupGeometry);
                           });
    }
};
#endif // LIMITEDPOPUPCOMBOBOX_H
