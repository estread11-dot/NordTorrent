#pragma once
#include <QColor>
#include <QProxyStyle>

class QApplication;

namespace nord::ui {

// Цвета, которых нет в системном оформлении Windows.
namespace colors {
inline const QColor surface{0xFF, 0xFF, 0xFF};
inline const QColor panel{0xF9, 0xF9, 0xF9};      // фон вкладки «Информация»
inline const QColor border{0xD4, 0xD4, 0xD4};
inline const QColor grid{0xE8, 0xE8, 0xE8};
inline const QColor plot{0xF6, 0xF6, 0xF6};       // поле графика
inline const QColor text{0x1A, 0x1A, 0x1A};
inline const QColor textMuted{0x62, 0x66, 0x6A};
inline const QColor accent{0x00, 0x78, 0xD4};     // выделение в боковой панели и настройках
inline const QColor down{0x1E, 0x88, 0xE5};       // загрузка — синий
inline const QColor up{0x4C, 0x9A, 0x2A};         // раздача — зелёный
inline const QColor downBar{0x84, 0xC2, 0xFF};    // заливка полос состояния
inline const QColor upBar{0xAB, 0xD6, 0x79};
inline const QColor pausedBar{0xCB, 0xD2, 0xD9};
inline const QColor errorBar{0xF4, 0xBF, 0xB8};
inline const QColor track{0xEA, 0xEA, 0xEA};
inline const QColor pieceEmpty{0xF1, 0xF0, 0xFF};
inline const QColor selection{0xE2, 0xED, 0xF9};  // выделенная строка таблицы
inline const QColor brand{0x6C, 0xAC, 0x39};      // зелёные кнопки и значок выбранной вкладки
inline const QColor tabOff{0xA9, 0xB2, 0xA4};     // значок невыбранной вкладки
inline const QColor progressLine{0x52, 0x50, 0xDC}; // тонкая линия общего хода
inline const QColor dark{0x2E, 0x33, 0x36};       // контуры пиктограмм
inline const QColor warning{0xB4, 0x6A, 0x00};
inline const QColor error{0xC4, 0x2B, 0x1C};
inline const QColor idle{0x9A, 0x9F, 0xA3};
inline const QColor tipBack{0x2E, 0x33, 0x36};
inline const QColor tipText{0xF4, 0xF6, 0xF7};
} // namespace colors

// Размер с учётом крупности системного шрифта. В Windows её можно увеличить отдельно
// от масштаба экрана (Специальные возможности → Размер текста). При обычном шрифте
// px(190) == 190, при тексте 150 % — 285.
int px(int v);

// Системное оформление Windows с небольшими поправками под крупный текст.
class Style : public QProxyStyle {
public:
    Style();
    void drawPrimitive(PrimitiveElement e, const QStyleOption *o, QPainter *p, const QWidget *w) const override;
    void drawControl(ControlElement e, const QStyleOption *o, QPainter *p, const QWidget *w) const override;
    void drawComplexControl(ComplexControl c, const QStyleOptionComplex *o, QPainter *p, const QWidget *w) const override;
    int pixelMetric(PixelMetric m, const QStyleOption *o, const QWidget *w) const override;
    int layoutSpacing(QSizePolicy::ControlType a, QSizePolicy::ControlType b, Qt::Orientation o, const QStyleOption *opt, const QWidget *w) const override;
    int styleHint(StyleHint h, const QStyleOption *o, const QWidget *w, QStyleHintReturn *r) const override;
    QSize sizeFromContents(ContentsType t, const QStyleOption *o, const QSize &s, const QWidget *w) const override;
    void polish(QWidget *w) override;
    using QProxyStyle::polish;

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    void drawDisabledFrame(QPainter *p, const QRect &r) const;
};

void applyTheme(QApplication &app);

} // namespace nord::ui
