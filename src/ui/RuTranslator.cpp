#include "ui/RuTranslator.h"

#include <QHash>

namespace nord::ui {

QString RuTranslator::translate(const char *context, const char *source, const char *, int) const
{
    static const QHash<QByteArray, QString> words = {
        // Кнопки
        {"OK", QStringLiteral("ОК")},
        {"&OK", QStringLiteral("&ОК")},
        {"Save", QStringLiteral("Сохранить")},
        {"&Save", QStringLiteral("&Сохранить")},
        {"Open", QStringLiteral("Открыть")},
        {"Cancel", QStringLiteral("Отмена")},
        {"&Cancel", QStringLiteral("&Отмена")},
        {"Close", QStringLiteral("Закрыть")},
        {"&Close", QStringLiteral("&Закрыть")},
        {"Apply", QStringLiteral("Применить")},
        {"Reset", QStringLiteral("Сбросить")},
        {"Help", QStringLiteral("Справка")},
        {"Discard", QStringLiteral("Не сохранять")},
        {"&Yes", QStringLiteral("&Да")},
        {"Yes to &All", QStringLiteral("Да для &всех")},
        {"&No", QStringLiteral("&Нет")},
        {"N&o to All", QStringLiteral("Н&ет для всех")},
        {"Abort", QStringLiteral("Прервать")},
        {"Retry", QStringLiteral("Повторить")},
        {"Ignore", QStringLiteral("Пропустить")},
        {"Restore Defaults", QStringLiteral("По умолчанию")},
        {"Show Details...", QStringLiteral("Подробнее…")},
        {"Hide Details...", QStringLiteral("Скрыть подробности")},
        // Меню полей ввода
        {"&Undo", QStringLiteral("&Отменить")},
        {"&Redo", QStringLiteral("&Повторить")},
        {"Cu&t", QStringLiteral("&Вырезать")},
        {"&Copy", QStringLiteral("&Копировать")},
        {"Copy &Link Location", QStringLiteral("Копировать &адрес ссылки")},
        {"&Paste", QStringLiteral("В&ставить")},
        {"Delete", QStringLiteral("Удалить")},
        {"Select All", QStringLiteral("Выделить всё")},
        {"&Select All", QStringLiteral("Выделить &всё")},
        {"&Step up", QStringLiteral("&Увеличить")},
        {"Step &down", QStringLiteral("У&меньшить")},
        // Полосы прокрутки
        {"Scroll here", QStringLiteral("Прокрутить сюда")},
        {"Top", QStringLiteral("В начало")},
        {"Bottom", QStringLiteral("В конец")},
        {"Page up", QStringLiteral("На страницу вверх")},
        {"Page down", QStringLiteral("На страницу вниз")},
        {"Scroll up", QStringLiteral("Прокрутить вверх")},
        {"Scroll down", QStringLiteral("Прокрутить вниз")},
        {"Left edge", QStringLiteral("К левому краю")},
        {"Right edge", QStringLiteral("К правому краю")},
        {"Page left", QStringLiteral("На страницу влево")},
        {"Page right", QStringLiteral("На страницу вправо")},
        {"Scroll left", QStringLiteral("Прокрутить влево")},
        {"Scroll right", QStringLiteral("Прокрутить вправо")},
    };
    // Имена клавиш в сочетаниях: короткие русские клавиатуры подписаны латиницей,
    // поэтому переводим только то, что иначе непонятно.
    static const QHash<QByteArray, QString> keys = {
        {"Up", QStringLiteral("↑")}, {"Down", QStringLiteral("↓")},
        {"Left", QStringLiteral("←")}, {"Right", QStringLiteral("→")},
        {"Space", QStringLiteral("Пробел")}, {"Del", QStringLiteral("Delete")},
    };
    const QByteArray key(source);
    if (qstrcmp(context, "QShortcut") == 0)
        return keys.value(key);
    return words.value(key);
}

} // namespace nord::ui
