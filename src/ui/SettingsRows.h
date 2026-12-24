#pragma once
#include <QGridLayout>
#include <QLabel>

#include "ui/Theme.h"

namespace nord::ui {

// Подпись слева, поле справа по общей вертикали — как в окнах настроек Windows.
class SettingsRows : public QGridLayout {
public:
    SettingsRows()
    {
        setHorizontalSpacing(px(10));
        setVerticalSpacing(px(6));
        setColumnStretch(0, 1);
    }
    SettingsRows *field(const QString &label, QWidget *w)
    {
        auto *l = new QLabel(label);
        l->setWordWrap(true);
        l->setBuddy(w);
        return field(l, w);
    }
    SettingsRows *field(QWidget *label, QWidget *w)
    {
        const int r = rowCount();
        addWidget(label, r, 0);
        addWidget(w, r, 1, Qt::AlignRight | Qt::AlignVCenter);
        return this;
    }
    SettingsRows *full(QWidget *w, int indent = 0)
    {
        const int r = rowCount();
        if (indent == 0) {
            addWidget(w, r, 0, 1, 2);
            return this;
        }
        auto *row = new QHBoxLayout;
        row->setContentsMargins(indent, 0, 0, 0);
        row->addWidget(w);
        addLayout(row, r, 0, 1, 2);
        return this;
    }
};

} // namespace nord::ui
