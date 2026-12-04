#include "colorscheme.h"

#include <QFile>
#include <QTest>
#include <qtermwidget.h>

/// The bundled qtermwidget fork embeds its keyboard layouts and color schemes
/// as Qt resources instead of installing files. Without the layouts no key
/// reaches the shell, so these tests check that the widget's own lookups find
/// them and that nvbeam's scheme reader can parse an embedded scheme.
class TestBundledTerminal : public QObject
{
    Q_OBJECT

private slots:
    void keyboardLayoutsAreEmbedded();
    void colorSchemesAreEmbedded();
    void embeddedSchemeIsReadable();
};

void TestBundledTerminal::keyboardLayoutsAreEmbedded()
{
    QVERIFY(QFile::exists(QStringLiteral(":/qtermwidget/kb-layouts/default.keytab")));
    // availableKeyBindings() lists the layout directory compiled into the
    // library, so this proves KB_LAYOUT_DIR points at the resources.
    QVERIFY(QTermWidget::availableKeyBindings().contains(QStringLiteral("default")));
}

void TestBundledTerminal::colorSchemesAreEmbedded()
{
    QVERIFY(QTermWidget::availableColorSchemes().contains(QStringLiteral("Linux")));
}

void TestBundledTerminal::embeddedSchemeIsReadable()
{
    QCOMPARE(findColorSchemeFile(QStringLiteral("Linux")),
             QStringLiteral(":/qtermwidget/color-schemes/Linux.colorscheme"));
    const TerminalScheme scheme = loadTerminalScheme(QStringLiteral("Linux"));
    QVERIFY(scheme.valid);
    QVERIFY(scheme.background.isValid());
    QVERIFY(scheme.foreground.isValid());
}

QTEST_MAIN(TestBundledTerminal)
#include "tst_bundledterminal.moc"
