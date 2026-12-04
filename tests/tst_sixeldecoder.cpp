#include <QTest>

#include <SixelDecoder.h>

using Konsole::SixelDecoder;

/// The Sixel decoder of the bundled qtermwidget fork, fed image data directly
/// (the part of "ESC P q ... ESC \" between 'q' and the terminator).
class TestSixelDecoder : public QObject
{
    Q_OBJECT

private slots:
    void fullSixelPaintsSixPixelsInTheCurrentColor();
    void bitZeroIsTheTopPixel();
    void repeatPaintsTheNextCharacterNTimes();
    void repeatFollowedByACommandStillRunsTheCommand();
    void dashStartsTheNextBandAndDollarReturnsToTheLeft();
    void hlsColorsAreOffsetLikeAVt340();
    void rasterAttributesSetTheSizeAndBackground();
    void bandPaddingBeyondTheAnnouncedHeightIsDropped();
    void transparentBackgroundLeavesUnpaintedPixelsClear();
    void aspectRatioStretchesTheHeight();
    void imagesAreCutOffAtTheMaximumSize();
    void nothingPaintedGivesANullImage();
    void abortDropsTheImage();
    void paletteDoesNotLeakIntoTheNextImage();

private:
    /// Decode @p data with background select @p p2 and return the image.
    static QImage decode(const QByteArray &data, int p2 = 1);
};

QImage TestSixelDecoder::decode(const QByteArray &data, int p2)
{
    SixelDecoder decoder;
    decoder.start(p2);
    for (char c : data)
        decoder.feed(char32_t(uchar(c)));
    return decoder.finish();
}

void TestSixelDecoder::fullSixelPaintsSixPixelsInTheCurrentColor()
{
    // '~' = 63 + '?': all six bits set. Register 1 defined as pure red.
    const QImage image = decode("#1;2;100;0;0~");
    QCOMPARE(image.size(), QSize(1, 6));
    for (int y = 0; y < 6; ++y)
        QCOMPARE(image.pixel(0, y), qRgb(255, 0, 0));
}

void TestSixelDecoder::bitZeroIsTheTopPixel()
{
    // '@' = '?' + 1: only bit 0, the top pixel of the band.
    const QImage image = decode("#1;2;0;100;0@");
    QCOMPARE(image.size(), QSize(1, 6));
    QCOMPARE(image.pixel(0, 0), qRgb(0, 255, 0));
    QCOMPARE(qAlpha(image.pixel(0, 1)), 0);
}

void TestSixelDecoder::repeatPaintsTheNextCharacterNTimes()
{
    const QImage image = decode("#1;2;0;0;100!5~");
    QCOMPARE(image.size(), QSize(5, 6));
    QCOMPARE(image.pixel(4, 5), qRgb(0, 0, 255));
}

void TestSixelDecoder::repeatFollowedByACommandStillRunsTheCommand()
{
    // A count with no sixel after it is dropped; the '#' that follows must
    // still select the color.
    const QImage image = decode("#1;2;100;0;0#2;2;0;100;0!3#1~");
    QCOMPARE(image.size(), QSize(1, 6));
    QCOMPARE(image.pixel(0, 0), qRgb(255, 0, 0));
}

void TestSixelDecoder::dashStartsTheNextBandAndDollarReturnsToTheLeft()
{
    const QImage image = decode("#1;2;100;0;0~~-#2;2;0;100;0~$#3;2;0;0;100@");
    QCOMPARE(image.size(), QSize(2, 12));
    QCOMPARE(image.pixel(1, 0), qRgb(255, 0, 0));
    // second band, first column: green, then its top pixel overpainted blue
    QCOMPARE(image.pixel(0, 6), qRgb(0, 0, 255));
    QCOMPARE(image.pixel(0, 7), qRgb(0, 255, 0));
    QCOMPARE(qAlpha(image.pixel(1, 6)), 0);
}

void TestSixelDecoder::hlsColorsAreOffsetLikeAVt340()
{
    // HLS hue 0 is blue on a VT340: 120 degrees here is red.
    const QImage image = decode("#1;1;120;50;100~");
    QCOMPARE(image.pixel(0, 0), QColor::fromHsl(0, 255, 127).rgb());
}

void TestSixelDecoder::rasterAttributesSetTheSizeAndBackground()
{
    // P2 = 0: unpainted pixels take register 0 (set to white here).
    const QImage image = decode("\"1;1;4;12#0;2;100;100;100#1;2;100;0;0~", 0);
    QCOMPARE(image.size(), QSize(4, 12));
    QCOMPARE(image.pixel(0, 0), qRgb(255, 0, 0));
    QCOMPARE(image.pixel(3, 11), qRgb(255, 255, 255));
}

void TestSixelDecoder::bandPaddingBeyondTheAnnouncedHeightIsDropped()
{
    // Announced 1 x 8: two bands paint 12 rows, the last 4 are padding.
    const QImage image = decode("\"1;1;1;8#1;2;100;0;0~-~");
    QCOMPARE(image.size(), QSize(1, 8));
}

void TestSixelDecoder::transparentBackgroundLeavesUnpaintedPixelsClear()
{
    const QImage image = decode("\"1;1;4;6#1;2;100;0;0~", 1);
    QCOMPARE(image.size(), QSize(4, 6));
    QCOMPARE(qAlpha(image.pixel(3, 0)), 0);
}

void TestSixelDecoder::aspectRatioStretchesTheHeight()
{
    // Pan:Pad = 2:1, each pixel twice as tall as wide.
    const QImage image = decode("\"2;1#1;2;100;0;0~");
    QCOMPARE(image.size(), QSize(1, 12));
}

void TestSixelDecoder::imagesAreCutOffAtTheMaximumSize()
{
    const QImage image = decode("#1;2;100;0;0!99999~");
    QCOMPARE(image.width(), SixelDecoder::MaxImageDimension);
}

void TestSixelDecoder::nothingPaintedGivesANullImage()
{
    QVERIFY(decode("#1;2;100;0;0").isNull());
}

void TestSixelDecoder::abortDropsTheImage()
{
    SixelDecoder decoder;
    decoder.start(1);
    decoder.feed('~');
    decoder.abort();
    QVERIFY(!decoder.isActive());
    QVERIFY(decoder.finish().isNull());
}

void TestSixelDecoder::paletteDoesNotLeakIntoTheNextImage()
{
    SixelDecoder decoder;
    decoder.start(1);
    for (char c : QByteArray("#1;2;100;0;0~"))
        decoder.feed(char32_t(c));
    decoder.finish();
    // Register 1 is back to its VT340 default (#3333CC) in a new image.
    decoder.start(1);
    for (char c : QByteArray("#1~"))
        decoder.feed(char32_t(c));
    QCOMPARE(decoder.finish().pixel(0, 0), qRgb(0x33, 0x33, 0xCC));
}

QTEST_MAIN(TestSixelDecoder)
#include "tst_sixeldecoder.moc"
