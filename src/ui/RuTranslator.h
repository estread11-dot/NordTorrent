#pragma once
#include <QTranslator>

namespace nord::ui {

// Русские подписи для стандартных кнопок, меню полей ввода и имён клавиш Qt.
class RuTranslator : public QTranslator {
public:
    using QTranslator::QTranslator;
    bool isEmpty() const override { return false; }
    QString translate(const char *context, const char *sourceText, const char *disambiguation, int n) const override;
};

} // namespace nord::ui
