#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QImage>
#include <QPainter>
#include <QTemporaryDir>
#include <QtTest>

#include "artgen/ArtGen.h"
#include "client/Art.h"
#include "core/content/ContentRegistry.h"

using namespace kot;
using namespace kot::client;
using kot::core::ContentRegistry;

namespace {
// Mean and largest difference per channel (0..255) between two pictures of one size.
std::pair<double, int> difference(const QImage& a, const QImage& b) {
    const QImage x = a.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    const QImage y = b.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    long long sum = 0;
    int worst = 0;
    for (int row = 0; row < x.height(); ++row)
        for (int col = 0; col < x.width(); ++col) {
            const QRgb p = x.pixel(col, row), q = y.pixel(col, row);
            for (const int d : {qRed(p) - qRed(q), qGreen(p) - qGreen(q), qBlue(p) - qBlue(q), qAlpha(p) - qAlpha(q)}) {
                sum += std::abs(d);
                worst = std::max(worst, std::abs(d));
            }
        }
    return {double(sum) / (x.width() * x.height() * 4), worst};
}

// How many clearly visible (non-transparent) pixels a picture has: catches a blank
// picture from a drawing branch that never ran.
int inkPixels(const QImage& img) {
    const QImage x = img.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    int n = 0;
    for (int row = 0; row < x.height(); ++row)
        for (int col = 0; col < x.width(); ++col)
            if (qAlpha(x.pixel(col, row)) > 24) ++n;
    return n;
}

QImage renderArt(const std::function<void(QPainter&, const QRectF&)>& draw) {
    return artgen::renderMaster(draw, 128);
}
}  // namespace

class TstArt : public QObject {
    Q_OBJECT
private slots:
    // A picture with the owner's colour is kept as base + tint (any colour from two
    // files): put together by the client it must look like the picture drawn in that
    // colour directly.
    void ownerColourIsPutTogetherFaithfully() {
        using DrawFn = std::function<void(QPainter&, const QRectF&, const QColor&)>;
        const QList<std::pair<QString, DrawFn>> pictures = {
            {"town", [](QPainter& p, const QRectF& r, const QColor& c) { artgen::drawTown(p, r, c); }},
            {"dwelling", [](QPainter& p, const QRectF& r, const QColor& c) { artgen::drawDwelling(p, r, c); }},
            {"hero", [](QPainter& p, const QRectF& r, const QColor& c) { artgen::drawHero(p, r, c, false, false, "knight"); }},
            {"mine", [](QPainter& p, const QRectF& r, const QColor& c) { artgen::drawSawmill(p, r, c); }},
            {"town2", [](QPainter& p, const QRectF& r, const QColor& c) { artgen::drawTownIcon(p, r, art::TownLook{c, "humans", 2, 6}); }},
        };
        QTemporaryDir dir;
        art::setArtDirectory(dir.path());
        for (const auto& [name, draw] : pictures) {
            const auto render = [&](const QColor& c) { return artgen::renderMaster([&](QPainter& p, const QRectF& r) { draw(p, r, c); }); };
            const QImage base = render(Qt::black);
            QVERIFY(base.save(dir.filePath(name + ".png")));
            QVERIFY(artgen::tintOf(base, render(Qt::white)).save(dir.filePath(name + ".tint.png")));
            for (const char* colour : {"#d62728", "#1f77b4", "#2ca02c", "#ff7f0e", "#9467bd", "#e377c2", "#9a9a9a"}) {
                const QColor c(colour);
                const QImage put = art::ownerSprite(name, c, 128).toImage();
                const QImage drawn = render(c).scaled(128, 128, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
                const auto [mean, worst] = difference(put, drawn);
                // Owner colours must be used linearly (artgen::towardsWhite, not QColor::lighter).
                QVERIFY2(mean < 0.5 && worst < 8, qPrintable(QStringLiteral("%1 in %2: mean %3, worst %4").arg(name, colour).arg(mean).arg(worst)));
            }
        }
        art::setArtDirectory(QString());
    }

    // Pictures come from their files, at any size; a missing one is a placeholder.
    void picturesAreLoadedFromFiles() {
        QTemporaryDir dir;
        QDir().mkpath(dir.filePath("test"));
        QImage green(art::kMasterSize, art::kMasterSize, QImage::Format_ARGB32_Premultiplied);
        green.fill(Qt::darkGreen);
        QVERIFY(green.save(dir.filePath("test/square.png")));
        art::setArtDirectory(dir.path());
        const QPixmap pm = art::sprite("test/square", 48);
        QCOMPARE(pm.size(), QSize(48, 48));
        QVERIFY(pm.toImage().pixelColor(24, 24).green() > 60);
        QVERIFY(art::hasPicture("test/square"));
        QVERIFY(!art::hasPicture("test/none"));
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("art: no picture .*test/none.png"));
        const QPixmap missing = art::sprite("test/none", 32);
        QCOMPARE(missing.size(), QSize(32, 32));
        QVERIFY(art::decoration("nothing", 1, 32).isNull());  // optional pictures: none, no placeholder
        art::setArtDirectory(QString());
    }

    // A hand-made picture in the custom folder wins over the generated one, and a
    // missing custom picture falls back to the generated art. A generated small copy
    // of the old picture is never mixed in with a new custom master.
    void customArtOverridesGenerated() {
        QTemporaryDir generated, custom;
        QDir().mkpath(generated.filePath("test"));
        QDir().mkpath(custom.filePath("test"));
        QImage green(art::kMasterSize, art::kMasterSize, QImage::Format_ARGB32_Premultiplied);
        green.fill(Qt::darkGreen);
        QVERIFY(green.save(generated.filePath("test/overlayMaster.png")));
        QVERIFY(green.scaled(128, 128).save(generated.filePath("test/overlayMaster@4.png")));
        QImage blue(art::kMasterSize, art::kMasterSize, QImage::Format_ARGB32_Premultiplied);
        blue.fill(Qt::darkBlue);
        QVERIFY(blue.save(generated.filePath("test/overlayFallback.png")));
        QImage red(art::kMasterSize, art::kMasterSize, QImage::Format_ARGB32_Premultiplied);
        red.fill(Qt::darkRed);
        QVERIFY(red.save(custom.filePath("test/overlayMaster.png")));
        art::setArtDirectory(generated.path(), custom.path());
        const QColor replaced = art::sprite("test/overlayMaster", 48).toImage().pixelColor(24, 24);
        QVERIFY2(replaced.red() > replaced.green(), "custom picture must win over generated master and its copy");
        const QColor fallback = art::sprite("test/overlayFallback", 48).toImage().pixelColor(24, 24);
        QVERIFY2(fallback.blue() > 60, "generated art is the fallback when there is no custom picture");
        QVERIFY(art::hasPicture("test/overlayMaster"));
        QCOMPARE(art::customArtDirectory(), custom.path());
        art::setArtDirectory(QString());
    }

    // The hand-made replacements keep the client's family contract: one master of
    // the right size plus the two smaller copies, opaque tiles and transparent props.
    void customArtReplacementsAreComplete() {
        const QDir custom(QDir(KOT_DATA_DIR).filePath("custom_art"));
        const QStringList tiles = {"terrain/grass/tile0", "terrain/sea/tile0", "terrain/sand/tile0",
                                   "terrain/dirt/tile0", "terrain/snow/tile0", "terrain/swamp/tile0"};
        const QStringList features = {"terrain/forest/feature0", "terrain/hills/feature0", "terrain/mountains/feature0"};
        const QStringList units = {"unit/militia/0", "unit/skeleton/0", "unit/archer/0", "unit/goblin/0",
                                   "unit/zombie/0", "unit/young_giant/0"};
        const auto check = [&](const QString& path, int side, bool transparent) {
            for (const QString& suffix : {QStringLiteral(".png"), QStringLiteral("@2.png"), QStringLiteral("@4.png")}) {
                const QString file = custom.filePath(path + suffix);
                QVERIFY2(QFile::exists(file), qPrintable(file + " is missing"));
                const QImage img(file);
                QVERIFY2(!img.isNull(), qPrintable(file + " cannot be read"));
                const int expected = suffix == QLatin1String("@2.png") ? side / 2
                                     : suffix == QLatin1String("@4.png") ? side / 4 : side;
                QCOMPARE(img.width(), expected);
                QCOMPARE(img.height(), expected);
                if (suffix == QLatin1String(".png"))
                    QCOMPARE(img.hasAlphaChannel(), transparent);
            }
        };
        for (const QString& path : tiles) check(path, 512, false);
        for (const QString& path : features) check(path, 1024, true);
        for (const QString& path : units) check(path, 512, true);
    }

    // The art folder has every picture the client asks for (run kot_artexport after
    // changing the content or the drawings), and the export writes the same files.
    void exportWritesEveryPicture() {
        ContentRegistry content;
        QStringList errors;
        QVERIFY2(content.loadFromDirectory(KOT_DATA_DIR, &errors), qPrintable(errors.join("\n")));
        QTemporaryDir dir;
        artgen::ExportStats stats;
        QString error;
        QVERIFY2(artgen::exportAll(content, dir.path(), &stats, &error), qPrintable(error));
        QVERIFY(stats.files > 1000);
        QStringList inData, inExport;
        const QDir art(QDir(KOT_DATA_DIR).filePath("art")), out(dir.path());
        for (QDirIterator it(dir.path(), {"*.png"}, QDir::Files, QDirIterator::Subdirectories); it.hasNext();)
            inExport << out.relativeFilePath(it.next());
        for (QDirIterator it(art.path(), {"*.png"}, QDir::Files, QDirIterator::Subdirectories); it.hasNext();)
            inData << art.relativeFilePath(it.next());
        inExport.sort();
        inData.sort();
        QCOMPARE(inData, inExport);
        QCOMPARE(QImage(out.filePath(art::path::unit("militia", 0) + ".png")).size(), QSize(art::kMasterSize, art::kMasterSize));
    }

    // Iron and bronze have their own map colours and ingot icons.
    void metalResourcesHaveTheirOwnArt() {
        const QColor iron = artgen::resourceColor("iron");
        const QColor bronze = artgen::resourceColor("bronze");
        QVERIFY2(iron.isValid() && bronze.isValid(), "iron and bronze need map colours");
        QVERIFY2(iron != bronze, "iron and bronze must have different colours");
        QVERIFY2(iron != artgen::resourceColor("gold"), "iron must not reuse gold's colour");
        QVERIFY2(bronze != artgen::resourceColor("gold"), "bronze must not reuse gold's colour");
        const auto icon = [](const QString& id) {
            return renderArt([&](QPainter& p, const QRectF& r) {
                artgen::drawResourceIcon(p, r, id, artgen::resourceColor(id));
            });
        };
        const QImage i = icon("iron"), b = icon("bronze");
        QVERIFY2(inkPixels(i) > 300, "iron ingot icon must not be blank");
        QVERIFY2(inkPixels(b) > 300, "bronze ingot icon must not be blank");
        const auto [mean, worst] = difference(i, b);
        QVERIFY2(mean > 0.5, qPrintable(QStringLiteral("iron/bronze ingots too alike: mean %1 worst %2").arg(mean).arg(worst)));
    }

    // Every unit of the three new races has its own picture, not the generic fallback.
    void newRaceUnitsHaveTheirOwnArt() {
        const QStringList ids = {
            "bone_acolyte", "bone_zealot", "crypt_creeper", "crypt_stalker", "soul_scribe", "soul_archivist",
            "sepulchral_guard", "sepulchral_lord", "bone_colossus", "bone_titan", "bone_overlord",
            "young_giant", "giant_warrior", "cave_troll", "cave_ogre", "boulder_thrower", "bombardier_giant",
            "ice_giant", "glacier_giant", "sky_giant", "storm_giant", "storm_king",
            "halfling_sling", "halfling_marksman", "pony_rider", "pony_lancer", "burrow_guard", "burrow_captain",
            "stronghold_guard", "stronghold_champion", "clan_champion", "clan_hero", "clan_legend"};
        const auto unit = [](const QString& id) {
            return renderArt([&](QPainter& p, const QRectF& r) { artgen::drawUnitIcon(p, r, id, 0); });
        };
        for (const QString& id : ids)
            QVERIFY2(inkPixels(unit(id)) > 300, qPrintable(id + QStringLiteral(": unit art is blank")));
        // One very different figure per race must not collapse to the same picture.
        const QImage necro = unit("bone_acolyte"), giant = unit("young_giant"), small = unit("halfling_sling");
        QVERIFY2(difference(necro, giant).first > 1.0, "necromancer and giant unit art must differ");
        QVERIFY2(difference(giant, small).first > 1.0, "giant and halfling unit art must differ");
        QVERIFY2(difference(necro, small).first > 1.0, "necromancer and halfling unit art must differ");
        // The elite ranks add a crown to their predecessor's shape.
        for (const auto& [base, elite] : {std::pair{QString("storm_giant"), QString("storm_king")},
                                          std::pair{QString("clan_hero"), QString("clan_legend")},
                                          std::pair{QString("bone_titan"), QString("bone_overlord")}})
            QVERIFY2(difference(unit(base), unit(elite)).first > 0.2,
                     qPrintable(QStringLiteral("%1 and its elite %2 must differ").arg(base, elite)));
    }

    // The six new hero classes have distinct portraits and rider pictures.
    void newClassesHaveTheirOwnPortraits() {
        const QStringList classes = {"boneweaver", "grave_knight", "stone_caller", "sky_shaman", "sheriff", "burrow_seer"};
        const auto portrait = [](const QString& cls) {
            return renderArt([&](QPainter& p, const QRectF& r) {
                artgen::drawPortrait(p, r, cls, QColor("#405060"), 1);
            });
        };
        for (const QString& cls : classes)
            QVERIFY2(inkPixels(portrait(cls)) > 300, qPrintable(cls + QStringLiteral(": portrait is blank")));
        const QImage bone = portrait("boneweaver"), stone = portrait("stone_caller"), sheriff = portrait("sheriff");
        QVERIFY2(difference(bone, stone).first > 0.5, "boneweaver and stone_caller portraits must differ");
        QVERIFY2(difference(stone, sheriff).first > 0.5, "stone_caller and sheriff portraits must differ");
        // Riders of the new classes also get their own look.
        const auto rider = [](const QString& cls) {
            return renderArt([&](QPainter& p, const QRectF& r) { artgen::drawHeroRider(p, r, QColor("#405060"), cls); });
        };
        QVERIFY2(inkPixels(rider("sky_shaman")) > 300, "sky_shaman rider art is blank");
        QVERIFY2(difference(rider("boneweaver"), rider("sheriff")).first > 0.3, "new class riders must differ");
    }

    // The three new races have their own town and scene art.
    void newRacesHaveTheirOwnTownArt() {
        const auto town = [](const QString& race) {
            return renderArt([&](QPainter& p, const QRectF& r) {
                artgen::drawTownIcon(p, r, art::TownLook{QColor("#c04040"), race, 2, 6});
            });
        };
        const QImage necro = town("necroman"), giant = town("giants"), small = town("halflings");
        QVERIFY2(inkPixels(necro) > 300 && inkPixels(giant) > 300 && inkPixels(small) > 300,
                 "new race town art is blank");
        QVERIFY2(difference(necro, giant).first > 1.0, "necroman and giants towns must differ");
        QVERIFY2(difference(giant, small).first > 1.0, "giants and halflings towns must differ");
        QVERIFY2(difference(necro, small).first > 1.0, "necroman and halflings towns must differ");
        const auto scene = [](const QString& race) {
            return renderArt([&](QPainter& p, const QRectF& r) { artgen::drawSceneBackdrop(p, r, race, false); });
        };
        const QImage sn = scene("necroman"), sg = scene("giants"), sh = scene("halflings");
        QVERIFY2(difference(sn, sg).first > 1.0, "necroman and giants scenes must differ");
        QVERIFY2(difference(sg, sh).first > 1.0, "giants and halflings scenes must differ");
    }
};

QTEST_MAIN(TstArt)
#include "tst_art.moc"
