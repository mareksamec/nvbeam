#include <QApplication>
#include <QSignalSpy>
#include <QTest>

#include <Emulation.h>
#include <ScreenWindow.h>
#include <Session.h>
#include <TerminalDisplay.h>
#include <Vt102Emulation.h>

using namespace Konsole;

/// Sixel images on a scaled screen (device pixel ratio 2, set by main()
/// below). Programs must be told the cell size in device pixels so they render
/// at the screen's resolution, and the display must draw those pixels 1:1
/// instead of stretching an image rendered for the logical grid.
class TestSixelScaled : public QObject
{
    Q_OBJECT

private slots:
    void cellPixelSizeFollowsTheScale();
    void programsAreToldTheCellSizeInDevicePixels();
    void imageIsDrawnAtDeviceResolution();
};

namespace
{
/// The scale main() sets for the whole test.
constexpr int Scale = 2;

// A 32 x 6 pixel image (one sixel band) of alternating 1 px columns: red on
// the even columns, blue on the odd ones. Stretched up, neighbouring device
// pixels would repeat a color; drawn 1:1 they alternate.
QByteArray stripedImage()
{
    QByteArray red;
    QByteArray blue;
    for (int i = 0; i < 16; ++i) {
        red += "~?";
        blue += "?~";
    }
    return "\033Pq\"1;1;32;6#1;2;100;0;0#2;2;0;0;100#1" + red + "$#2" + blue + "\033\\";
}
}

void TestSixelScaled::cellPixelSizeFollowsTheScale()
{
    TerminalDisplay display;
    display.resize(400, 200);
    display.show();
    QVERIFY(QTest::qWaitForWindowExposed(&display));
    QCOMPARE(display.devicePixelRatioF(), qreal(Scale));
    QCOMPARE(display.cellPixelSize(),
             QSize(display.fontWidth() * Scale, display.fontHeight() * Scale));
}

/// End to end through Session, which is what the app uses: the XTWINOPS
/// replies carry the device pixel cell size, not the logical one.
void TestSixelScaled::programsAreToldTheCellSizeInDevicePixels()
{
    Session session;
    auto *display = new TerminalDisplay();
    display->resize(400, 200);
    session.addView(display);
    display->show();
    QVERIFY(QTest::qWaitForWindowExposed(display));

    QByteArray reply;
    connect(session.emulation(), &Emulation::sendData, this,
            [&reply](const char *data, int length) { reply.append(data, length); });
    const QByteArray query = "\033[16t";
    session.emulation()->receiveData(query.constData(), query.size());
    QCOMPARE(reply, QStringLiteral("\033[6;%1;%2t")
                        .arg(display->fontHeight() * Scale)
                        .arg(display->fontWidth() * Scale)
                        .toLatin1());
    delete display;
}

void TestSixelScaled::imageIsDrawnAtDeviceResolution()
{
    TerminalDisplay display;
    display.resize(400, 200);
    Vt102Emulation emulation;
    display.setScreenWindow(emulation.createWindow());
    // As Session wires it: the screen takes the display's size as soon as the
    // display has one, so the window never spans more lines than the screen
    // (ScreenWindow::currentLine() asserts on that in debug builds).
    connect(&display, &TerminalDisplay::changedContentSizeSignal, &emulation,
            [&] { emulation.setImageSize(display.lines(), display.columns()); });
    display.setBackgroundColor(Qt::white);
    display.show();
    QVERIFY(QTest::qWaitForWindowExposed(&display));

    // As Session wires it: the emulation measures images in device pixels.
    const QSize cell = display.cellPixelSize();
    emulation.setImageSize(display.lines(), display.columns());
    emulation.setCellSize(cell.height(), cell.width());
    const QByteArray image = stripedImage();
    emulation.receiveData(image.constData(), image.size());
    display.updateImage();

    const QImage shot = display.grab().toImage();
    QCOMPARE(shot.devicePixelRatio(), qreal(Scale));
    // grab() is in device pixels; the origin is in logical ones.
    const QPoint origin = (display.contentsRect().topLeft()
                           + QPoint(display.margin(), display.margin())) * Scale;
    const int y = origin.y() + 2;
    for (int x = 0; x < 32; ++x) {
        const QColor expected = x % 2 == 0 ? QColor(Qt::red) : QColor(Qt::blue);
        QCOMPARE(shot.pixelColor(origin.x() + x, y), expected);
    }
    // The image ends after its 32 device pixels: the next ones are background.
    QCOMPARE(shot.pixelColor(origin.x() + 32 + 2, y), QColor(Qt::white));
}

int main(int argc, char **argv)
{
    // Set before the application exists: the offscreen screen then reports a
    // device pixel ratio of 2, like a scaled monitor.
    qputenv("QT_SCALE_FACTOR", QByteArray::number(Scale));
    QApplication app(argc, argv);
    TestSixelScaled test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_sixelscaled.moc"
