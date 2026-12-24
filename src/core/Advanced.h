#pragma once
// Раздел настроек «Дополнительно»: тонкие параметры движка. У каждого есть действие —
// значение передаётся в libtorrent под именем setting.

#include <QString>
#include <QStringList>
#include <QVector>

namespace nord {

struct AdvancedOption {
    const char *name;    // как видит пользователь
    const char *setting; // имя параметра libtorrent
    enum Kind { Bool, Int } kind;
    int def, min, max;
    const char *hint;
};

const QVector<AdvancedOption> &advancedOptions();

// Изменённые значения хранятся списком «имя=значение».
int advancedValue(const QStringList &changed, const AdvancedOption &o);
void setAdvancedValue(QStringList &changed, const AdvancedOption &o, int value);

} // namespace nord
