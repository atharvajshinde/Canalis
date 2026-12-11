// The desktop's colour scheme for the UI. Canalis always takes its colours from the desktop (on KDE: the
// active colour scheme, via the Qt palette that Plasma's platform theme sets, plus the status colours from
// kdeglobals). Updates live when the scheme changes. The fixed light/dark palettes exist only for --theme,
// which tests use to get the same picture on every machine.
#pragma once

#include <QColor>
#include <QObject>
#include <QPalette>
#include <QString>
#include <QtQml/qqmlregistration.h>

namespace canalis::app {

class DesktopTheme final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(bool dark READ dark NOTIFY changed)
    Q_PROPERTY(QColor bg READ bg NOTIFY changed)
    Q_PROPERTY(QColor sidebar READ sidebar NOTIFY changed)
    Q_PROPERTY(QColor surface READ surface NOTIFY changed)
    Q_PROPERTY(QColor button READ button NOTIFY changed)
    Q_PROPERTY(QColor userBubble READ userBubble NOTIFY changed)
    Q_PROPERTY(QColor text READ text NOTIFY changed)
    Q_PROPERTY(QColor muted READ muted NOTIFY changed)
    Q_PROPERTY(QColor border READ border NOTIFY changed)
    Q_PROPERTY(QColor accent READ accent NOTIFY changed)
    Q_PROPERTY(QColor accentText READ accentText NOTIFY changed)
    Q_PROPERTY(QColor focus READ focus NOTIFY changed)
    Q_PROPERTY(QColor selection READ selection NOTIFY changed)
    Q_PROPERTY(QColor selectedText READ selectedText NOTIFY changed)
    Q_PROPERTY(QColor link READ link NOTIFY changed)
    Q_PROPERTY(QColor codeBg READ codeBg NOTIFY changed)
    Q_PROPERTY(QColor danger READ danger NOTIFY changed)
    Q_PROPERTY(QColor success READ success NOTIFY changed)
    Q_PROPERTY(QColor warning READ warning NOTIFY changed)
    Q_PROPERTY(QColor diffAddBg READ diffAddBg NOTIFY changed)
    Q_PROPERTY(QColor diffDelBg READ diffDelBg NOTIFY changed)
    Q_PROPERTY(QColor rowHover READ rowHover NOTIFY changed)
    Q_PROPERTY(QColor rowCurrent READ rowCurrent NOTIFY changed)
    // "desktop", or "fixed-light" / "fixed-dark" under --theme.
    Q_PROPERTY(QString source READ source NOTIFY changed)

public:
    explicit DesktopTheme(QObject *parent = nullptr);

    // The status colours (negative, positive, neutral) a KDE scheme defines, if any.
    struct StatusColors {
        QColor negative;
        QColor positive;
        QColor neutral;
        QColor focus;
    };
    // Reads [Colors:View] from a kdeglobals file. Missing keys stay invalid.
    static StatusColors readKdeGlobals(const QString &path);
    // Tests point this at a fixture; empty means the user's kdeglobals.
    static void setKdeGlobalsPath(const QString &path);

    bool dark() const { return m_dark; }
    QColor bg() const { return m_bg; }
    QColor sidebar() const { return m_sidebar; }
    QColor surface() const { return m_surface; }
    QColor button() const { return m_button; }
    QColor userBubble() const { return m_userBubble; }
    QColor text() const { return m_text; }
    QColor muted() const { return m_muted; }
    QColor border() const { return m_border; }
    QColor accent() const { return m_accent; }
    QColor accentText() const { return m_accentText; }
    QColor focus() const { return m_focus; }
    QColor selection() const { return m_selection; }
    QColor selectedText() const { return m_selectedText; }
    QColor link() const { return m_link; }
    QColor codeBg() const { return m_codeBg; }
    QColor danger() const { return m_danger; }
    QColor success() const { return m_success; }
    QColor warning() const { return m_warning; }
    QColor diffAddBg() const { return m_diffAddBg; }
    QColor diffDelBg() const { return m_diffDelBg; }
    QColor rowHover() const { return m_rowHover; }
    QColor rowCurrent() const { return m_rowCurrent; }
    QString source() const { return m_source; }

    // Re-reads the palette and kdeglobals. Runs by itself when the desktop palette changes.
    Q_INVOKABLE void reload();

signals:
    void changed();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void fromPalette(const QPalette &p, const StatusColors &status);
    void fixed(bool dark);

    bool m_dark = false;
    QColor m_bg, m_sidebar, m_surface, m_button, m_userBubble, m_text, m_muted, m_border, m_accent,
        m_accentText, m_focus, m_selection, m_selectedText, m_link, m_codeBg, m_danger, m_success, m_warning,
        m_diffAddBg, m_diffDelBg, m_rowHover, m_rowCurrent;
    QString m_source;
};

} // namespace canalis::app
