#include <QSignalSpy>
#include <QTest>

#include <Screen.h>
#include <ScreenWindow.h>
#include <Vt102Emulation.h>

using namespace Konsole;

/// Sixel images going through the bundled qtermwidget's terminal emulation:
/// bytes as a program writes them, the image list the screen keeps, and the
/// replies programs use to detect Sixel support. No window is involved.
class TestSixelEmulation : public QObject
{
    Q_OBJECT

private slots:
    void init();
    void cleanup();

    void sixelImageIsPlacedAtTheCursor();
    void cursorMovesBelowTheImage();
    void textUnderTheImageIsErased();
    void otherDcsStringsAreNotImages();
    void cancelDropsTheImage();
    void escapeSequenceAfterTheImageStillWorks();
    void imageScrollsWithTheText();
    void imageLeavesWithTheLastLineOfHistory();
    void textOverTheImageRemovesIt();
    void eraseDisplayRemovesTheImage();
    void sixelScrollingOffPlacesTheImageTopLeft();
    void primaryDeviceAttributesAdvertiseSixel();
    void graphicsAttributesAreReported();
    void pixelSizesAreReported();

private:
    void write(const QByteArray &bytes);
    QByteArray takeReply();
    Screen *screen() const { return m_window->screen(); }

    Vt102Emulation *m_emulation = nullptr;
    ScreenWindow *m_window = nullptr;
    QByteArray m_reply;
};

namespace
{
// A 2 x 32 pixel red image (raster attributes "1;1;2;32): two lines of
// 16 px cells. Its six bands paint 36 px; the last 4 are band padding.
const QByteArray TwoLineImage = "\033Pq\"1;1;2;32#1;2;100;0;0~~-~~-~~-~~-~~-~~\033\\";
}

void TestSixelEmulation::init()
{
    m_emulation = new Vt102Emulation();
    m_emulation->setImageSize(10, 40);
    m_emulation->setCellSize(16, 8); // height, width
    m_window = m_emulation->createWindow();
    connect(m_emulation, &Emulation::sendData, this,
            [this](const char *data, int length) { m_reply.append(data, length); });
    m_reply.clear();
}

void TestSixelEmulation::cleanup()
{
    delete m_emulation;
    m_emulation = nullptr;
    m_window = nullptr;
}

void TestSixelEmulation::write(const QByteArray &bytes)
{
    m_emulation->receiveData(bytes.constData(), bytes.size());
}

QByteArray TestSixelEmulation::takeReply()
{
    QByteArray reply = m_reply;
    m_reply.clear();
    return reply;
}

void TestSixelEmulation::sixelImageIsPlacedAtTheCursor()
{
    write("ab");
    write(TwoLineImage);
    QCOMPARE(screen()->images().size(), size_t(1));
    const TerminalImage &image = screen()->images().front();
    QCOMPARE(image.row, 0);
    QCOMPARE(image.column, 2);
    QCOMPARE(image.columns, 1);
    QCOMPARE(image.rows, 2); // 32 px / 16 px
    QCOMPARE(image.pixmap.size(), QSize(2, 32));
}

void TestSixelEmulation::cursorMovesBelowTheImage()
{
    write(TwoLineImage);
    QCOMPARE(screen()->getCursorY(), 2);
    QCOMPARE(screen()->getCursorX(), 0);
}

void TestSixelEmulation::textUnderTheImageIsErased()
{
    write("xyz\r");
    write(TwoLineImage);
    QCOMPARE(screen()->images().size(), size_t(1));
    // The first cell (under the image) is blank, the rest of the line stays.
    Character line[40];
    screen()->getImage(line, 40, 0, 0);
    QCOMPARE(QChar(line[0].character), QChar(' '));
    QCOMPARE(QChar(line[1].character), QChar('y'));
}

void TestSixelEmulation::otherDcsStringsAreNotImages()
{
    write("\033P+q544e\033\\"); // XTGETTCAP
    write("\033P$qm\033\\");    // DECRQSS
    QVERIFY(screen()->images().empty());
    write("after");
    QCOMPARE(screen()->getCursorX(), 5);
}

void TestSixelEmulation::cancelDropsTheImage()
{
    write("\033Pq#1;2;100;0;0~~\030");
    QVERIFY(screen()->images().empty());
    write("ok");
    QCOMPARE(screen()->getCursorX(), 2);
}

void TestSixelEmulation::escapeSequenceAfterTheImageStillWorks()
{
    // ESC [ ends the image (like ST) and is then a normal CSI sequence.
    write("\033Pq#1;2;100;0;0~~\033[5;5H");
    QCOMPARE(screen()->images().size(), size_t(1));
    QCOMPARE(screen()->getCursorY(), 4);
    QCOMPARE(screen()->getCursorX(), 4);
}

void TestSixelEmulation::imageScrollsWithTheText()
{
    m_emulation->setHistory(HistoryTypeBuffer(100));
    write(TwoLineImage);
    write(QByteArray(10, '\n')); // from line 2, the last 3 newlines scroll
    QCOMPARE(screen()->images().size(), size_t(1));
    QVERIFY(screen()->images().front().row < 0); // now in the history
}

void TestSixelEmulation::imageLeavesWithTheLastLineOfHistory()
{
    // No history: once the image's last line scrolls off the top it is gone.
    m_emulation->setHistory(HistoryTypeNone());
    write(TwoLineImage);
    write(QByteArray(8, '\n'));
    QCOMPARE(screen()->images().size(), size_t(1));
    write(QByteArray(4, '\n'));
    QVERIFY(screen()->images().empty());
}

void TestSixelEmulation::textOverTheImageRemovesIt()
{
    write(TwoLineImage);
    write("\033[2;1HX"); // line 2, column 1: inside the image
    QVERIFY(screen()->images().empty());
}

void TestSixelEmulation::eraseDisplayRemovesTheImage()
{
    write(TwoLineImage);
    write("\033[1;1H\033[J");
    QVERIFY(screen()->images().empty());
}

void TestSixelEmulation::sixelScrollingOffPlacesTheImageTopLeft()
{
    write("\033[?80h\033[5;5H");
    write(TwoLineImage);
    QCOMPARE(screen()->images().size(), size_t(1));
    QCOMPARE(screen()->images().front().row, 0);
    QCOMPARE(screen()->images().front().column, 0);
    QCOMPARE(screen()->getCursorY(), 4); // unchanged
}

void TestSixelEmulation::primaryDeviceAttributesAdvertiseSixel()
{
    write("\033[c");
    QCOMPARE(takeReply(), QByteArray("\033[?62;1;4c"));
}

void TestSixelEmulation::graphicsAttributesAreReported()
{
    write("\033[?1;1S");
    QCOMPARE(takeReply(), QByteArray("\033[?1;0;256S"));
    write("\033[?2;1S");
    QCOMPARE(takeReply(), QByteArray("\033[?2;0;4096;4096S"));
}

void TestSixelEmulation::pixelSizesAreReported()
{
    write("\033[16t");
    QCOMPARE(takeReply(), QByteArray("\033[6;16;8t"));
    write("\033[14t");
    QCOMPARE(takeReply(), QByteArray("\033[4;160;320t")); // 10 x 16, 40 x 8
}

QTEST_MAIN(TestSixelEmulation)
#include "tst_sixelemulation.moc"
