#include <QTest>
#include <QWidget>

#include <ScreenWindow.h>
#include <TerminalDisplay.h>
#include <Vt102Emulation.h>

using namespace Konsole;

/// Sixel images drawn by the bundled qtermwidget's TerminalDisplay. Renders
/// the widget into an image (offscreen platform) and checks the pixels.
class TestSixelDisplay : public QObject
{
    Q_OBJECT

private slots:
    void imageIsVisibleUnderParentStyleSheet();
};

namespace
{
// A 32 x 12 pixel red image: two bands of six pixels.
const QByteArray RedImage = "\033Pq\"1;1;32;12#1;2;100;0;0!32~-!32~\033\\";
const QColor SchemeBackground(Qt::white);
// The panel's style sheet background, as nvbeam's TerminalPanel sets it.
const QString ParentStyleSheet = QStringLiteral("background: #202020;");
}

/// A style sheet background on a parent widget changes the display's palette.
/// The cells must still be compared with the color scheme's background, or
/// every cell is painted over the image and nothing of it shows.
void TestSixelDisplay::imageIsVisibleUnderParentStyleSheet()
{
    QWidget panel;
    panel.setStyleSheet(ParentStyleSheet);
    panel.resize(400, 200);
    auto *display = new TerminalDisplay(&panel);
    display->resize(panel.size());

    Vt102Emulation emulation;
    display->setScreenWindow(emulation.createWindow());
    // As Session wires it: the screen takes the display's size as soon as the
    // display has one, so the window never spans more lines than the screen
    // (ScreenWindow::currentLine() asserts on that in debug builds).
    connect(display, &TerminalDisplay::changedContentSizeSignal, &emulation,
            [&] { emulation.setImageSize(display->lines(), display->columns()); });
    // As in the app: the color scheme is set before the panel is shown, and
    // showing it applies the style sheet over the display's palette.
    display->setBackgroundColor(SchemeBackground);
    panel.show();
    QVERIFY(QTest::qWaitForWindowExposed(&panel));
    // The precondition for the bug: the palette no longer matches the scheme.
    QVERIFY(display->palette().window().color() != SchemeBackground);

    emulation.setImageSize(display->lines(), display->columns());
    emulation.setCellSize(display->fontHeight(), display->fontWidth());
    emulation.receiveData(RedImage.constData(), RedImage.size());
    display->updateImage();

    const QImage shot = display->grab().toImage();
    const QPoint origin = display->contentsRect().topLeft()
                          + QPoint(display->margin(), display->margin());
    // Inside the image: red. Right of it, on the same line: the scheme's
    // background, not the style sheet's.
    QCOMPARE(shot.pixelColor(origin + QPoint(4, 4)), QColor(Qt::red));
    QCOMPARE(shot.pixelColor(origin + QPoint(32 + 2 * display->fontWidth(), 4)),
             SchemeBackground);
}

QTEST_MAIN(TestSixelDisplay)
#include "tst_sixeldisplay.moc"
