#pragma once
#include "ui/Widgets.h"

namespace nord::ui {

class HelpDialog : public BaseDialog {
    Q_OBJECT
public:
    enum Topic { Guide, Faq };
    HelpDialog(Topic topic, QWidget *parent);
};

class AboutDialog : public BaseDialog {
    Q_OBJECT
public:
    explicit AboutDialog(QWidget *parent);
};

} // namespace nord::ui
