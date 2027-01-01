#include "client/GamePage.h"
#include "client/Dialogs.h"
#include "client/LoadDialog.h"
#include "client/TextLine.h"
#include "net/ActionTiming.h"
#include "core/content/IdJson.h"

#include <QMessageBox>

#include <QComboBox>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QToolButton>
#include <QMenu>
#include <QActionGroup>
#include <QCheckBox>
#include <QClipboard>
#include <QSettings>
#include <QApplication>
#include <QMetaEnum>
#include <QToolTip>
#include <QCursor>
#include <QAction>
#include <QDialog>
#include <QShortcut>
#include <QStyle>
#include <QTimer>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QHeaderView>
#include <QLocale>
#include <QStringList>
#include <QTableWidget>

#include <algorithm>

#include "client/BattleResultDialog.h"
#include "client/BattleView.h"
#include "client/HelpDialog.h"
#include "client/MeetDialog.h"
#include "client/Art.h"
#include "client/MapView.h"
#include "client/MarketDialog.h"
#include "client/MovePlanner.h"
#include "client/Panels.h"
#include "client/SaveGameDialog.h"
#include "client/Settings.h"
#include "client/SpellBook.h"
#include "client/Toast.h"
#include "client/GameOverDialog.h"
#include "core/rules/MapSites.h"
#include "client/HeroDialog.h"
#include "client/MiniMap.h"
#include "client/Sound.h"
#include "client/TownDialog.h"
#include "core/content/ContentRegistry.h"
#include "net/Protocol.h"

namespace kot::client {

namespace {
// KOT_TIMING: how long every widget's paint takes (by class and object name), added to
// the action's timing line. The map and battle report their own parts.
class PaintSpy : public QObject {
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject* obj, QEvent* event) override {
        if (m_busy.contains(event)) return false;  // the event being handed on below
        switch (event->type()) {
        case QEvent::Timer: case QEvent::MetaCall: case QEvent::LayoutRequest: case QEvent::Resize: case QEvent::Move:
        case QEvent::Polish: case QEvent::PolishRequest: case QEvent::UpdateRequest: case QEvent::Show: case QEvent::StyleChange: {
            // Other work in the event loop: by event and receiver class (only what takes time).
            // (Named first: the receiver may delete itself while handling it.)
            const QString name = QStringLiteral("event %1 %2").arg(QString::fromLatin1(QMetaEnum::fromType<QEvent::Type>().valueToKey(event->type())),
                                                                  QString::fromLatin1(obj->metaObject()->className()));
            m_busy.insert(event);
            const qint64 t0 = net::timing::now();
            QCoreApplication::sendEvent(obj, event);
            const qint64 ns = net::timing::now() - t0;
            m_busy.remove(event);
            if (ns > 200000) net::timing::add(name, ns);
            return true;
        }
        default: break;
        }
        if (event->type() != QEvent::Paint || !obj->isWidgetType()) return false;
        auto* w = static_cast<QWidget*>(obj);
        QString name = QString::fromLatin1(w->metaObject()->className());
        if (!w->objectName().isEmpty()) name += QLatin1Char('#') + w->objectName();
        if (name.startsWith(QLatin1String("QWidget")) && w->parentWidget())  // a viewport: name its owner
            name = QString::fromLatin1(w->parentWidget()->metaObject()->className()) + QStringLiteral(" viewport");
        m_busy.insert(event);
        const qint64 t0 = net::timing::now();
        QCoreApplication::sendEvent(obj, event);
        net::timing::add(QStringLiteral("paint ") + name, net::timing::now() - t0);
        m_busy.remove(event);
        return true;
    }

private:
    QSet<QEvent*> m_busy;  // events being handed on (nested ones are timed too)
};
}  // namespace

GamePage::GamePage(net::LobbyClient* client, const core::ContentRegistry* content, QWidget* parent)
    : QWidget(parent), m_client(client), m_content(content) {
    auto* outer = new QVBoxLayout(this);
    auto* top = new QHBoxLayout();
    auto* menuButton = new QToolButton(this);
    menuButton->setObjectName("gameMenuButton");
    menuButton->setText(tr("\u2630 Game"));
    menuButton->setPopupMode(QToolButton::InstantPopup);
    auto* menu = new QMenu(menuButton);
    menu->setObjectName("gameMenu");
    menuButton->setMenu(menu);
    top->addWidget(menuButton);
    m_status = new TextLine(this);
    m_status->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    m_status->setMinimumWidth(560);
    m_status->setObjectName("statusLabel");
    top->addWidget(m_status);
    m_resources = new ResourceBar(content, this);
    top->addWidget(m_resources, 1);
    outer->addLayout(top);
    m_week = new WeekBar(this);
    outer->addWidget(m_week);

    auto* middle = new QHBoxLayout();
    m_centre = new QStackedWidget(this);
    m_map = new MapView(content, this);
    m_map->setObjectName("mapView");
    m_battleView = new BattleView(content, this);
    m_battleView->setObjectName("battleView");
    m_centre->addWidget(m_map);
    m_centre->addWidget(m_battleView);
    middle->addWidget(m_centre, 1);
    connect(m_battleView, &BattleView::actionRequested, this,
            [this](const QJsonObject& body) { send(net::msg::battleAction, body, tr("Battle")); });

    auto* side = new QVBoxLayout();
    m_miniMap = new MiniMap(content, this);
    m_miniMap->setObjectName("miniMap");
    side->addWidget(m_miniMap);
    m_players = new QLabel(this);
    m_players->setObjectName("playerColours");
    m_players->setWordWrap(true);
    m_players->setToolTip(tr("Each side's colour (rings on the map, flags, roofs and banners), its towns and heroes"));
    connect(m_players, &QLabel::linkActivated, this, [this]() { showKingdoms(); });
    side->addWidget(m_players);
    m_heroCombo = new QComboBox(this);
    m_heroCombo->setObjectName("heroCombo");
    {
        // The hero list and a button that brings the map back to him (Home).
        auto* row = new QHBoxLayout();
        row->addWidget(m_heroCombo, 1);
        auto* home = new QToolButton(this);
        home->setObjectName("centreOnHeroButton");
        home->setText(tr("\u2316"));
        home->setToolTip(tr("Look at the selected hero (Home)"));
        home->setMinimumSize(30, 26);
        connect(home, &QToolButton::clicked, this, [this]() {
            if (const ViewHero* h = m_view.hero(m_selectedHero)) m_map->centerOn(h->pos);
        });
        row->addWidget(home);
        side->addLayout(row);
    }
    m_heroPanel = new HeroPanel(content, this);
    side->addWidget(m_heroPanel);
    m_heroInfo = new QLabel(this);
    m_heroInfo->setObjectName("heroInfo");
    m_heroInfo->setWordWrap(true);
    m_heroInfo->setTextFormat(Qt::RichText);
    m_heroInfo->setAlignment(Qt::AlignTop);
    side->addWidget(m_heroInfo);
    m_levelUp = new QPushButton(tr("Level up: choose a trait"), this);
    m_levelUp->setObjectName("levelUpButton");
    {
        QFont f = m_levelUp->font();
        f.setPointSizeF(std::max(f.pointSizeF() + 2.0, 13.0));
        f.setBold(true);
        m_levelUp->setFont(f);
        m_levelUp->setMinimumHeight(40);
    }
    side->addWidget(m_levelUp);
    m_heroDialog = new HeroDialog(content, this);
    connect(m_heroPanel, &HeroPanel::clicked, this, [this]() {
        if (m_selectedHero) m_heroDialog->showHero(m_view, m_selectedHero);
    });
    connect(m_heroDialog, &HeroDialog::commandRequested, this,
            [this](const QString& type, const QJsonObject& body, const QString& what) { send(type, body, what); });
    m_meetDialog = new MeetDialog(content, this);
    connect(m_meetDialog, &MeetDialog::commandRequested, this,
            [this](const QString& type, const QJsonObject& body, const QString& what) { send(type, body, what); });
    m_castSpell = new QPushButton(tr("Cast spell..."), this);
    m_castSpell->setObjectName("castAdventureSpellButton");
    side->addWidget(m_castSpell);
    auto* townsLabel = new QLabel(tr("<b>My towns</b> (T: next town, O or double-click: open)"), this);
    townsLabel->setWordWrap(true);
    side->addWidget(townsLabel);
    m_townList = new QListWidget(this);
    m_townList->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_townList->setTextElideMode(Qt::ElideRight);
    m_townList->setObjectName("townList");
    m_townList->setMaximumHeight(120);
    side->addWidget(m_townList);
    m_buildAndBuy = new QPushButton(tr("Build, then buy units"), this);
    m_buildAndBuy->setObjectName("buildAndBuyButton");
    m_buyAll = new QPushButton(tr("Buy all units"), this);
    m_buyAll->setObjectName("buyAllButton");
    m_sendUnits = new QPushButton(tr("Bring dwelling units home"), this);
    m_sendUnits->setObjectName("sendUnitsButton");
    m_sendUnits->setToolTip(tr("Moves the units waiting in your dwellings on the map to your nearest town, "
                               "where you can buy them for gold. Nothing is bought for you."));
    m_save = menu->addAction(tr("Save game...\tCtrl+S"));
    m_save->setObjectName("saveAction");
    m_load = menu->addAction(tr("Load game...\tCtrl+L"));
    m_load->setObjectName("loadAction");
    QAction* tokenAction = menu->addAction(tr("Game token..."));
    tokenAction->setObjectName("gameTokenAction");
    connect(tokenAction, &QAction::triggered, this, [this]() { showGameToken(); });
    QAction* goalAction = menu->addAction(tr("Show scenario goal...\tG"));
    goalAction->setObjectName("showGoalAction");
    connect(goalAction, &QAction::triggered, this, &GamePage::showGoal);
    m_leave = menu->addAction(tr("Leave game and return to setup..."));
    m_leave->setObjectName("leaveGameAction");
    connect(m_leave, &QAction::triggered, this, &GamePage::leaveGame);
    menu->addSeparator();
    QAction* zoomIn = menu->addAction(tr("Bigger map icons\t+"));
    QAction* zoomOut = menu->addAction(tr("Smaller map icons\t-"));
    connect(zoomIn, &QAction::triggered, this, [this]() { m_map->zoomStep(1); });
    connect(zoomOut, &QAction::triggered, this, [this]() { m_map->zoomStep(-1); });
    QMenu* sizes = menu->addMenu(tr("Map icon size"));
    for (const int step : art::kZoomSteps)
        connect(sizes->addAction(tr("%1 pixels").arg(step)), &QAction::triggered, this, [this, step]() { m_map->setTileSize(step); });
    QAction* gridAction = menu->addAction(tr("Show grid (big icons)"));
    gridAction->setCheckable(true);
    gridAction->setChecked(m_map->showGrid());
    connect(gridAction, &QAction::toggled, this, [this](bool on) { m_map->setShowGrid(on); });
    // How fast heroes walk on the map: yours and everybody else's (Instant: no walk).
    for (const bool own : {true, false}) {
        QMenu* speedMenu = menu->addMenu(own ? tr("Your heroes move") : tr("Other heroes move"));
        speedMenu->setObjectName(own ? "ownSpeedMenu" : "otherSpeedMenu");
        auto* group = new QActionGroup(speedMenu);
        using S = MapView::WalkSpeed;
        for (const auto& [speed, label] : {std::pair{S::Slow, tr("Slow")}, std::pair{S::Normal, tr("Normal")}, std::pair{S::Fast, tr("Fast")},
                                           std::pair{S::Instant, own ? tr("Instant") : tr("Instant (do not show)")}}) {
            QAction* a = speedMenu->addAction(label);
            a->setCheckable(true);
            a->setChecked(MapView::walkSpeed(own) == speed);
            group->addAction(a);
            connect(a, &QAction::triggered, this, [own, speed]() { MapView::setWalkSpeed(own, speed); });
        }
    }
    QAction* kingdoms = menu->addAction(tr("Kingdoms overview...\tK"));
    connect(kingdoms, &QAction::triggered, this, [this]() { showKingdoms(); });
    QAction* market = menu->addAction(tr("Market...\tM"));
    connect(market, &QAction::triggered, this, [this]() { openMarket(); });
    QAction* remind = menu->addAction(tr("Remind me before ending the turn"));
    remind->setCheckable(true);
    connect(menu, &QMenu::aboutToShow, this, [remind]() { remind->setChecked(QSettings().value(QStringLiteral("game/endTurnReminder"), true).toBool()); });
    connect(remind, &QAction::toggled, this, [](bool on) { QSettings().setValue(QStringLiteral("game/endTurnReminder"), on); });
    QAction* mute = menu->addAction(tr("Sound"));
    mute->setCheckable(true);
    mute->setChecked(!sound::muted());
    connect(mute, &QAction::toggled, this, [](bool on) { sound::setMuted(!on); });
    connect(menu, &QMenu::aboutToShow, this, [mute]() { mute->setChecked(!sound::muted()); });
    QAction* help = menu->addAction(tr("Help\tF1"));
    help->setObjectName("helpAction");
    connect(help, &QAction::triggered, this, [this]() { showHelp(); });
    menu->addSeparator();
    QAction* where = menu->addAction(tr("Settings are saved in %1").arg(settingsFile()));
    where->setEnabled(false);
    connect(m_save, &QAction::triggered, this, &GamePage::saveGame);
    connect(m_load, &QAction::triggered, this, &GamePage::loadGame);
    m_endTurn = new QPushButton(tr("End turn"), this);
    m_endTurn->setObjectName("endTurnButton");
    {
        QFont f = m_endTurn->font();
        f.setPointSizeF(std::max(f.pointSizeF() + 3.0, 14.0));
        f.setBold(true);
        m_endTurn->setFont(f);
        m_endTurn->setMinimumHeight(44);
    }
    m_buildAndBuy->setIcon(art::buttonIcon("build"));
    m_buyAll->setIcon(art::buttonIcon("buy"));
    m_sendUnits->setIcon(art::buttonIcon("wagon"));
    m_endTurn->setIcon(art::buttonIcon("end"));
    m_castSpell->setIcon(art::buttonIcon("spell"));
    for (QPushButton* b : {m_buildAndBuy, m_buyAll, m_sendUnits, m_endTurn, m_castSpell}) b->setIconSize(QSize(22, 22));
    side->addWidget(m_buildAndBuy);
    side->addWidget(m_buyAll);
    side->addWidget(m_sendUnits);
    side->addStretch(1);
    side->addWidget(m_endTurn);
    auto* sideHolder = new QWidget(this);
    sideHolder->setLayout(side);
    sideHolder->setFixedWidth(270);
    middle->addWidget(sideHolder);
    outer->addLayout(middle, 1);

    m_log = new QPlainTextEdit(this);
    m_log->setObjectName("logView");
    m_log->setReadOnly(true);
    m_log->setMaximumBlockCount(300);
    m_log->setMaximumHeight(110);
    m_hoverInfo = new TextLine(this);
    m_hoverInfo->setObjectName("hoverInfo");
    outer->addWidget(m_hoverInfo);
    connect(m_map, &MapView::hoverInfo, m_hoverInfo, [this](const QString& text) { m_hoverInfo->setText(text); });
    outer->addWidget(m_log);
    // The map's zoom step is remembered.
    m_map->setTileSize(QSettings().value(QStringLiteral("map/tileSize"), art::kDefaultTile).toInt());
    connect(m_map, &MapView::zoomChanged, this, [](int size) { QSettings().setValue(QStringLiteral("map/tileSize"), size); });

    m_townDialog = new TownDialog(content, this);

    connect(m_map, &MapView::tileClicked, this, &GamePage::onTileClicked);
    connect(m_map, &MapView::tileShiftClicked, this, [this](core::Pos tile) {
        const ViewTown* t = m_view.townCovering(tile);
        if (t && t->mine) m_townDialog->showTown(m_view, t->id);
        else onTileClicked(tile);
    });
    connect(m_map, &MapView::tileDoubleClicked, this, [this](core::Pos tile) {
        const ViewHero* at = m_view.heroAt(tile);
        if (at && at->owner == m_view.you) return selectHero(at->id);
        if (!m_selectedHero) return;
        if (const ViewTown* t = m_view.townCovering(tile)) tile = t->pos;
        m_routes.insert(m_selectedHero, tile);
        m_map->setRoute(tile);
        goAlongRoute();
    });
    connect(m_map, &MapView::scrolled, this, [this]() { m_miniMap->setVisibleTiles(m_map->visibleTiles()); });
    connect(m_miniMap, &MiniMap::centerRequested, this, [this](core::Pos t) {
        m_map->centerOn(t);
        m_miniMap->setVisibleTiles(m_map->visibleTiles());
    });
    // Keyboard: E end turn, N next hero, C centre on the hero, T open the town,
    // Ctrl+S save and Ctrl+L load (the Game menu does the same).
    const auto shortcut = [this](const char* keys, auto fn) {
        auto* s = new QShortcut(QKeySequence(QString::fromLatin1(keys)), this);
        s->setContext(Qt::WidgetWithChildrenShortcut);
        connect(s, &QShortcut::activated, this, fn);
    };
    shortcut("E", [this]() { if (m_endTurn->isEnabled()) m_endTurn->click(); });
    shortcut("N", [this]() { selectNextHero(); });
    shortcut("Return", [this]() { goAlongRoute(); });
    shortcut("+", [this]() { m_map->zoomStep(1); });
    shortcut("=", [this]() { m_map->zoomStep(1); });
    shortcut("-", [this]() { m_map->zoomStep(-1); });
    shortcut("Enter", [this]() { goAlongRoute(); });
    shortcut("M", [this]() { openMarket(); });
    shortcut("K", [this]() { showKingdoms(); });
    shortcut("G", [this]() { showGoal(); });
    shortcut("F1", [this]() { showHelp(); });
    shortcut("H", [this]() {
        if (m_selectedHero) m_heroDialog->showHero(m_view, m_selectedHero);
    });
    shortcut("Home", [this]() {
        if (const ViewHero* h = m_view.hero(m_selectedHero)) m_map->centerOn(h->pos);
    });
    shortcut("C", [this]() {
        if (const ViewHero* h = m_view.hero(m_selectedHero)) m_map->centerOn(h->pos);
    });
    // T: the next of your towns (the map looks there), O: open it, B: open the
    // next one that can build today.
    shortcut("T", [this]() {
        const QList<const ViewTown*> towns = m_view.myTowns();
        if (towns.isEmpty()) return;
        int index = 0;
        for (int i = 0; i < towns.size(); ++i)
            if (towns[i]->id == m_selectedTown) index = (i + 1) % towns.size();
        selectTown(towns[index]->id);
    });
    shortcut("O", [this]() {
        const ViewTown* t = m_view.town(m_selectedTown);
        if (!t) {
            const ViewHero* h = m_view.hero(m_selectedHero);
            t = h ? m_view.townAt(h->pos) : nullptr;
        }
        if (!t && !m_view.myTowns().isEmpty()) t = m_view.myTowns().first();
        if (t && t->mine) m_townDialog->showTown(m_view, t->id);
    });
    shortcut("B", [this]() { openNextTownToBuild(); });
    shortcut("Ctrl+S", [this]() { saveGame(); });
    shortcut("Ctrl+L", [this]() { loadGame(); });
    m_endTurn->setToolTip(tr("End your turn (E)"));
    m_pulse = new QTimer(this);
    m_pulse->setInterval(650);
    connect(m_pulse, &QTimer::timeout, this, [this]() {
        m_pulseOn = !m_pulseOn;
        m_endTurn->setProperty("pulse", m_pulseOn);
        m_endTurn->style()->unpolish(m_endTurn);
        m_endTurn->style()->polish(m_endTurn);
    });
    // Keep the battle screen up until its last events finish; a timeout guard
    // still lets the result through if an animation is stuck.
    m_resultTimer = new QTimer(this);
    m_resultTimer->setInterval(50);
    connect(m_resultTimer, &QTimer::timeout, this, [this]() {
        m_resultElapsed += m_resultTimer->interval();
        if (m_battleView->isAnimating() && m_resultElapsed < 4000) return;
        finishBattleResult();
    });
    connect(m_map, &MapView::tileRightClicked, this, &GamePage::onTileRightClicked);
    connect(m_heroCombo, &QComboBox::activated, this, [this](int i) { selectHero(m_heroCombo->itemData(i).toInt()); });
    connect(m_levelUp, &QPushButton::clicked, this, [this]() {
        if (m_selectedHero) m_heroDialog->showHero(m_view, m_selectedHero);  // picks are made there
    });
    connect(m_castSpell, &QPushButton::clicked, this, &GamePage::castAdventureSpell);
    connect(m_townList, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) { selectTown(item->data(Qt::UserRole).toInt()); });
    connect(m_townList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) {
        m_townDialog->showTown(m_view, item->data(Qt::UserRole).toInt());
    });
    connect(m_endTurn, &QPushButton::clicked, this, [this]() {
        // A level-up pick not made yet is easy to forget: ask first.
        QStringList waiting;
        for (const ViewHero* h : m_view.myHeroes())
            if (h->pendingTraitPicks > 0) waiting << h->name;
        if (!waiting.isEmpty()) {
            QMessageBox box(QMessageBox::Question, tr("Level up"),
                            tr("%1 can still choose a trait from the level-up. End the turn anyway?").arg(waiting.join(", ")),
                            QMessageBox::NoButton, this);
            QPushButton* choose = box.addButton(tr("Choose a trait"), QMessageBox::AcceptRole);
            box.addButton(tr("End turn"), QMessageBox::DestructiveRole);
            box.setDefaultButton(choose);
            box.exec();
            if (box.clickedButton() == choose) {
                for (const ViewHero* h : m_view.myHeroes())
                    if (h->pendingTraitPicks > 0) {
                        selectHero(h->id);
                        m_heroDialog->showHero(m_view, h->id);
                        break;
                    }
                return;
            }
        }
        // Heroes with steps left and towns that could still build are easy to
        // forget too (the reminder can be turned off).
        if (QSettings().value(QStringLiteral("game/endTurnReminder"), true).toBool()) {
            QStringList walkers, builders;
            for (const ViewHero* h : m_view.myHeroes()) {
                if (h->movementPoints < 100) continue;
                // A plotted route whose next step costs more than is left today
                // (red on the map) waits for tomorrow: no reminder for that hero.
                if (const auto r = m_routes.constFind(h->id); r != m_routes.cend()) {
                    MovePlanner planner;
                    planner.prepare(m_view, *m_content, h->id);
                    const MovePlan plan = planner.plan(*r);
                    if (plan.found && plan.affordable == 0) continue;
                }
                walkers << h->name;
            }
            for (const ViewTown* t : m_view.myTowns())
                if (t->canBuildToday(m_view.day)) builders << t->name;
            if (!walkers.isEmpty() || !builders.isEmpty()) {
                QStringList lines;
                if (!walkers.isEmpty()) lines << tr("Heroes with steps left: <b>%1</b>").arg(walkers.join(", ").toHtmlEscaped());
                if (!builders.isEmpty()) lines << tr("Towns that can still build today: <b>%1</b>").arg(builders.join(", ").toHtmlEscaped());
                QMessageBox box(QMessageBox::Question, tr("End the turn?"), lines.join("<br>") + tr("<br><br>End the turn anyway?"),
                                QMessageBox::NoButton, this);
                box.setTextFormat(Qt::RichText);
                QPushButton* back = box.addButton(tr("Not yet"), QMessageBox::RejectRole);
                box.addButton(tr("End turn"), QMessageBox::AcceptRole);
                auto* never = new QCheckBox(tr("Do not remind me again (Game menu turns it back on)"), &box);
                box.setCheckBox(never);
                box.setDefaultButton(back);
                box.exec();
                if (never->isChecked()) QSettings().setValue(QStringLiteral("game/endTurnReminder"), false);
                if (box.clickedButton() == back) {
                    if (!walkers.isEmpty()) selectNextHero();
                    return;
                }
            }
        }
        send(net::msg::endTurn, {}, tr("End turn"));
        // Say so at once: waiting for the server's reply made the note feel late, and
        // a short stay is enough (it is only a confirmation).
        Toast::show(this, art::buttonIcon(QStringLiteral("end")).pixmap(64),
                    tr("<b style='color:#ffd84a'>Turn ended</b>"), 1400);
    });
    connect(m_buildAndBuy, &QPushButton::clicked, this, [this]() {
        send(net::msg::buildThenBuy, {{"useTrade", true}}, tr("Build, then buy units"));
    });
    connect(m_buyAll, &QPushButton::clicked, this, [this]() { send(net::msg::buyAllUnits, {{"useTrade", true}}, tr("Buy all units")); });
    m_buyAll->setToolTip(tr("Buy as many units as possible in every town, trading spare resources if needed"));
    connect(m_sendUnits, &QPushButton::clicked, this, [this]() {
        send(net::msg::sendDwellingUnits, {}, tr("Send dwelling units to the closest town"));
    });
    connect(m_townDialog, &TownDialog::commandRequested, this,
            [this](const QString& type, const QJsonObject& body, const QString& what) { send(type, body, what); });

    connect(m_client, &net::LobbyClient::gameStateChanged, this, &GamePage::onViewChanged);
    connect(m_client, &net::LobbyClient::commandResult, this, [this](int replyTo, const QJsonObject& info) {
        if (m_loadListSeq && replyTo == m_loadListSeq) {
            m_loadListSeq = 0;
            showLoadDialog(info["games"].toArray());
            return;
        }
        const Pending p = m_pending.take(replyTo);
        const QString text = describeResult(p.type, info);
        // A found artifact: a note that fades by itself, saying whether it is worn.
        {
            const QJsonArray found = info["foundArtifacts"].toArray();
            const QJsonArray stowed = info["stowedArtifacts"].toArray();
            for (const QJsonValue& v : found) {
                const core::ArtifactDef* a = m_content->artifact(core::ArtifactId(v.toInt(-1)));
                if (!a) continue;
                const bool carried = stowed.contains(v);
                const QString where = carried ? tr("Put in the backpack: something is already worn there. Open the hero (H) to swap.")
                                              : tr("Worn at once.");
                Toast::show(this, art::artifactIcon(a->key, 128),
                            tr("<b style='color:#ffd84a; font-size:13pt'>Found the %1!</b><br>%2<br><i>%3</i>")
                                .arg(a->name.toHtmlEscaped(), a->description.toHtmlEscaped(), where));
            }
            if (!found.isEmpty()) sound::play(sound::Effect::Bell);
            if (info.contains("visitedSite")) {  // a place to visit: what the hero got
                const QJsonObject v = info["visitedSite"].toObject();
                const QString site = v["site"].toString();
                Toast::show(this, art::siteSprite(site, true, 128),
                            tr("<b style='color:#ffd84a; font-size:13pt'>%1</b><br>%2").arg(core::siteName(site), v["result"].toString().toHtmlEscaped()));
                sound::play(sound::Effect::Spell);
            }
        }
        using sound::Effect;
        if (p.type == net::msg::moveHero) {
            sound::play(info["battleStarted"].toBool() ? Effect::Drums : Effect::Step);
            // The map stops at the last walked tile, not the clicked one. Say so
            // plainly: otherwise a mine one step further looks like a failed capture.
            const QString stopped = moveStopNotice(info);
            if (!stopped.isEmpty())
                Toast::show(this, art::buttonIcon(QStringLiteral("army")).pixmap(64),
                            tr("<b style='color:#ffd84a'>Move stopped</b><br>%1").arg(stopped.toHtmlEscaped()));
        }
        if (p.type == net::msg::moveHero && info.contains("joinOffer")) offerToJoin(info["joinOffer"].toObject());
        if (p.type == net::msg::moveHero && info.contains("chestOffer")) {
            offerChest(info["chestOffer"].toObject());
            sound::play(Effect::Coins);
        }
        if (p.type == net::msg::answerChest && info["took"].toString() == "gold") sound::play(Effect::Coins);
        if (p.type == net::msg::answerChest && info["took"].toString() == "experience") sound::play(Effect::Bell);
        // Play the final blow too. Skipping the events when the battle ended was
        // exactly why the last attack was never seen (only the result popped up).
        if (p.type == net::msg::battleAction || p.type == net::msg::moveHero || p.type == net::msg::answerJoin) {
            const QJsonArray events = info["events"].toArray();
            if (!events.isEmpty()) m_battleView->playEvents(events);
        }
        if (p.type == net::msg::endTurn) sound::play(Effect::Click);  // the note came at once, on the click
        else if (p.type == net::msg::castSpell) sound::play(Effect::Spell);
        else if (p.type == net::msg::buyAllUnits || p.type == net::msg::recruit || p.type == net::msg::build ||
                 p.type == net::msg::buildThenBuy || p.type == net::msg::hireHero)
            sound::play(Effect::Coins);
        if (p.type == net::msg::battleAction && info["battleOver"].toBool()) {
            bool cast = false, strike = false;
            for (const QJsonValue& v : info["events"].toArray()) {
                const QString t = v.toObject()["type"].toString();
                cast = cast || t == "cast";
                strike = strike || t == "attack" || t == "shoot" || t == "retaliate";
            }
            if (cast) sound::play(Effect::Spell);
            else if (strike) sound::play(Effect::Clash);
        }
        if (!text.isEmpty()) log(QStringLiteral("%1: %2").arg(p.what.isEmpty() ? tr("Done") : p.what, text));
    });
    connect(m_client, &net::LobbyClient::errorReceived, this, [this](const QString&, const QString& text, int replyTo) {
        const Pending p = m_pending.take(replyTo);
        log(QStringLiteral("\u26A0 %1%2").arg(p.what.isEmpty() ? QString() : p.what + ": ", text));
    });

    onViewChanged();
}

QString GamePage::logText() const { return m_log->toPlainText(); }

QStringList GamePage::ownershipChanges(const GameView& before, const GameView& after) {
    QStringList out;
    if (before.you == 0 || after.you == 0) return out;  // no game yet
    const auto ownerName = [&after](int owner) -> QString {
        if (owner == after.you) return QObject::tr("you");
        const ViewPlayer* p = after.player(owner);
        return p ? p->name : QObject::tr("somebody");
    };
    const auto add = [&](const QString& thing, int oldOwner, int newOwner) {
        // Taking an unowned thing is not a take-over; neither is losing one to neutral.
        if (oldOwner == newOwner || oldOwner == 0 || newOwner == 0) return;
        const QString was = ownerName(oldOwner);
        const QString now = ownerName(newOwner);
        if (newOwner == after.you)
            out << QObject::tr("You took a %1 from %2.").arg(thing, was);
        else if (oldOwner == after.you)
            out << QObject::tr("%1 took your %2.").arg(now, thing);
        else if (oldOwner != 0)
            out << QObject::tr("%1 took a %2 from %3.").arg(now, thing, was);
        else
            out << QObject::tr("%1 took a %2.").arg(now, thing);
    };
    // Match by id: a thing that merely came into sight is not a take-over.
    const auto check = [&](const auto& news, const auto& olds, const QString& thing) {
        for (const auto& n : news) {
            const auto it = std::find_if(olds.begin(), olds.end(), [&](const auto& o) { return o.id == n.id; });
            if (it != olds.end()) add(thing, it->owner, n.owner);
        }
    };
    check(after.mines, before.mines, QObject::tr("mine"));
    check(after.towns, before.towns, QObject::tr("town"));
    check(after.dwellings, before.dwellings, QObject::tr("dwelling"));
    return out;
}

void GamePage::showKingdoms() {
    // One row per player: what everybody can see on the map (towns, heroes, mines)
    // and how strong the armies are (other teams only roughly).
    const ViewPlayer* me = m_view.player(m_view.you);
    QDialog dialog(this);
    dialog.setWindowTitle(tr("Kingdoms"));
    auto* layout = new QVBoxLayout(&dialog);
    auto* goal = new QLabel(tr("<b>Day %1.</b> Goal: %2. %3.")
                                .arg(m_view.day).arg(m_view.victory.toHtmlEscaped(), m_view.defeat.toHtmlEscaped()), &dialog);
    goal->setWordWrap(true);
    layout->addWidget(goal);
    auto* table = new QTableWidget(static_cast<int>(m_view.players.size()), 6, &dialog);
    table->setObjectName("kingdomsTable");
    table->setHorizontalHeaderLabels({tr("Player"), tr("Towns"), tr("Heroes"), tr("Mines"), tr("Army strength"), tr("State")});
    table->verticalHeader()->setVisible(false);
    table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table->setSelectionMode(QAbstractItemView::NoSelection);
    table->setAlternatingRowColors(true);
    const int mine = me ? me->armyValue : 0;
    for (int row = 0; row < m_view.players.size(); ++row) {
        const ViewPlayer& pl = m_view.players[row];
        const bool friendOrMe = me && pl.team == me->team;
        QString name = pl.name;
        if (pl.id == m_view.you) name = tr("%1 (you)").arg(name);
        else if (friendOrMe) name = tr("%1 (ally)").arg(name);
        auto* who = new QTableWidgetItem(name);
        who->setForeground(QColor(pl.color));
        table->setItem(row, 0, who);
        for (int c = 1; c <= 3; ++c) {
            auto* item = new QTableWidgetItem(QString::number(c == 1 ? pl.towns : c == 2 ? pl.heroes : pl.mines));
            item->setTextAlignment(Qt::AlignCenter);
            table->setItem(row, c, item);
        }
        QString strength = friendOrMe ? QLocale().toString(pl.armyValue) : tr("about %1").arg(QLocale().toString(pl.armyValue));
        if (pl.id != m_view.you && mine > 0 && !pl.eliminated)
            strength += tr(" (%1x yours)").arg(double(pl.armyValue) / mine, 0, 'f', 1);
        auto* army = new QTableWidgetItem(strength);
        army->setToolTip(tr("What all the player's units cost in gold"));
        table->setItem(row, 4, army);
        const QString state = pl.eliminated ? tr("out of the game")
                              : pl.townlessDaysLeft == 1 ? tr("no town: out tomorrow")
                              : pl.townlessDaysLeft > 1 ? tr("no town: out in %1 days").arg(pl.townlessDaysLeft)
                              : pl.id == m_view.currentPlayer ? tr("playing now") : QString();
        auto* st = new QTableWidgetItem(state);
        if (pl.townlessDaysLeft > 0) st->setForeground(QColor("#ff7060"));
        table->setItem(row, 5, st);
    }
    table->resizeColumnsToContents();
    table->horizontalHeader()->setStretchLastSection(true);
    layout->addWidget(table);
    auto* close = new QPushButton(tr("Close"), &dialog);
    connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
    layout->addWidget(close, 0, Qt::AlignRight);
    dialog.resize(640, 120 + 34 * static_cast<int>(m_view.players.size()));
    dialog.exec();
}

void GamePage::log(const QString& text) { m_log->appendPlainText(text); }

QString GamePage::unitName(core::UnitTypeId id) const {
    const core::UnitDef* u = m_content->unit(id);
    return u ? u->name : QString();
}

void GamePage::send(const QString& type, const QJsonObject& body, const QString& what) {
    const int seq = m_client->sendCommand(type, body);
    if (seq == 0) {
        log(tr("Not connected."));
        return;
    }
    m_pending.insert(seq, {type, what});
    net::timing::sent(seq, type);
}

void GamePage::onViewChanged() {
    net::timing::viewStart();
    if (net::timing::enabled()) {
        static bool noted = false;
        if (!noted) {
            noted = true;
            qApp->installEventFilter(new PaintSpy(qApp));
            net::timing::note(QStringLiteral("screen: pixel ratio %1, window %2x%3, map %4x%5")
                                  .arg(devicePixelRatioF()).arg(window()->width()).arg(window()->height())
                                  .arg(m_map->viewport()->width()).arg(m_map->viewport()->height()));
        }
    }
    GameView view;
    QString error;
    if (!parseGameView(m_client->view(), &view, &error)) {
        if (!m_client->view().isEmpty()) log(tr("Bad view from the server: %1").arg(error));
        return;
    }
    net::timing::phase("parse");
    const GameView before = m_view;
    const bool wasMyTurn = m_view.isMyTurn() && m_view.you == view.you;
    const bool first = (m_view.you == 0);
    // The AI takes its whole turn between two views: remember what changed hands.
    const QStringList takeovers = ownershipChanges(before, view);
    // Hot-seat: the game moved on to another player at this computer.
    // (Within a battle between two of them the field is the same for both: no curtain.)
    const bool handover = m_view.you != 0 && view.you != m_view.you && !(view.battle.present && m_view.battle.present);
    if (handover) {
        m_centered = false;
        m_selectedHero = 0;
        m_townDialog->hide();
        m_heroDialog->hide();
        if (m_market) m_market->hide();
        const ViewPlayer* next = view.player(view.you);
        showHandover(next ? next->name : tr("the next player"), next ? QColor(next->color) : QColor("#999999"));
    }
    rememberObjects(&view);
    rememberHeroes(&view);
    // In a battle: a stack gone from the field is written down (the rest is seen there).
    if (m_view.battle.present && view.battle.present && !handover) {
        for (const ViewBattleUnit& old : m_view.battle.units) {
            if (view.battle.unit(old.id)) continue;
            const bool mine = old.side == m_view.battle.yourSide;
            log(mine ? tr("Your %1 (%2) were wiped out.").arg(unitName(old.unit)).arg(old.count)
                     : tr("The enemy %1 (%2) were wiped out.").arg(unitName(old.unit)).arg(old.count));
        }
    }
    m_view = view;
    if (!m_view.myHeroes().isEmpty()) {
        bool stillThere = false;
        for (const ViewHero* h : m_view.myHeroes()) stillThere = stillThere || h->id == m_selectedHero;
        if (!stillThere) m_selectedHero = m_view.myHeroes().first()->id;
    } else {
        m_selectedHero = 0;
    }
    net::timing::phase("objects");
    // The adventure map and minimap are hidden during a battle: brought up to date
    // when it is over (each costs a few ms per battle step).
    if (!m_view.battle.present || first || handover) {
        m_map->setView(m_view);
        m_map->setSelectedHero(m_selectedHero);
        syncRoutes();
        net::timing::phase("map");
        m_miniMap->setView(m_view);
        m_miniMap->setVisibleTiles(m_map->visibleTiles());
        net::timing::phase("minimap");
    }
    for (const QString& msg : takeovers) {
        log(msg);
        Toast::show(this, art::buttonIcon(QStringLiteral("army")).pixmap(48),
                    QStringLiteral("<b style='color:#ffd84a'>%1</b>").arg(msg.toHtmlEscaped()));
    }
    {
        // Who is who: a shield in each player's colour; you, your allies, whose turn;
        // towns and heroes, and the days left for a player who lost his last town.
        const ViewPlayer* me = m_view.player(m_view.you);
        QStringList parts;
        for (const ViewPlayer& pl : m_view.players) {
            QString name = pl.name.toHtmlEscaped();
            if (pl.id == m_view.you) name = tr("%1 (you)").arg(name);
            else if (me && pl.team && pl.team == me->team) name = tr("%1 (ally)").arg(name);
            if (pl.id == m_view.currentPlayer) name = QStringLiteral("<b>%1</b>").arg(name);
            QString line = QStringLiteral("<span style='color:%1; font-size:14pt'>&#x25C6;</span>&nbsp;%2").arg(pl.color, name);
            if (pl.away && !pl.eliminated) line += QStringLiteral(" <span style='color:#9a8a70'>%1</span>").arg(tr("(away)"));
            if (pl.eliminated) {
                line = QStringLiteral("<s>%1</s> %2").arg(line, tr("out"));
            } else {
                line += QStringLiteral(" <span style='color:#bfb39a'>%1</span>").arg((pl.towns == 1 ? tr("1 town") : tr("%1 towns").arg(pl.towns)) + QStringLiteral(", ")
                                                                               + (pl.heroes == 1 ? tr("1 hero") : tr("%1 heroes").arg(pl.heroes)));
                if (pl.townlessDaysLeft > 0)
                    line += QStringLiteral(" <span style='color:#ff7060'>%1</span>").arg(pl.townlessDaysLeft == 1 ? tr("no town: out tomorrow") : tr("no town: out in %1 days").arg(pl.townlessDaysLeft));
            }
            parts << line;
        }
        parts << QStringLiteral("<span style='color:#9a9a9a; font-size:14pt'>&#x25C7;</span>&nbsp;%1 &nbsp; <a href='kingdoms' style='color:#e8c872'>%2</a>")
                     .arg(tr("neutral"), tr("Overview (K)"));
        m_players->setText(parts.join(QStringLiteral("<br>")));
    }
    if (!m_centered && m_selectedHero) {
        const ViewHero* h = m_view.hero(m_selectedHero);
        if (h) m_map->centerOn(h->pos);
        m_centered = true;
    }
    updateStatus();
    updateHeroPanel();
    net::timing::phase("panels");
    m_townDialog->refresh(m_view);
    if (m_market && m_market->isVisible()) m_market->setView(m_view);
    m_heroDialog->refresh(m_view);
    m_meetDialog->refresh(m_view);
    net::timing::phase("dialogs");
    if (m_view.isMyTurn() && !wasMyTurn && m_view.day > 1) {
        log(tr("Day %1: your turn.").arg(m_view.day));
        const int weekDay = (m_view.day - 1) % 7 + 1;
        m_map->showBanner(weekDay == 1 ? tr("Week %1").arg((m_view.day - 1) / 7 + 1) : tr("Day %1").arg(m_view.day),
                          weekDay == 1 && !m_view.weekEventName.isEmpty() ? m_view.weekEventName : tr("day %1 of the week").arg(weekDay));
    }
    if (first && !m_view.victory.isEmpty()) log(tr("Goal: %1. %2.").arg(m_view.victory, m_view.defeat));
    // The scenario's story: the intro once at the start, each day's news as it comes.
    if (first && !m_view.intro.isEmpty()) {
        auto* box = new QMessageBox(QMessageBox::NoIcon, tr("The story"), m_view.intro, QMessageBox::Ok, this);
        box->setObjectName("storyBox");
        makeSingleAnswerDismissable(box);
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->setModal(false);
        box->show();
    }
    if (!m_view.news.isEmpty() && m_view.day != m_newsDay) {
        m_newsDay = m_view.day;
        for (const QString& n : m_view.news) {
            log(tr("Day %1: %2").arg(m_view.day).arg(n));
            Toast::show(this, art::buttonIcon(QStringLiteral("end")).pixmap(64), QStringLiteral("<b style='color:#ffd84a'>%1</b>").arg(n.toHtmlEscaped()));
        }
    }
    // A new week brings its event.
    const int week = (m_view.day - 1) / 7 + 1;
    if (week != m_announcedWeek) {
        if (!first && week > m_announcedWeek && !m_view.weekEventName.isEmpty()) {
            const QString text = tr("Week %1: %2. %3").arg(week).arg(m_view.weekEventName, m_view.weekEventText);
            sound::play(sound::Effect::Bell);
            log(text);
            if (m_view.weekEventName != QLatin1String("A quiet week")) {
                // A note that fades by itself: the week's event should not stop the player.
                Toast::show(this, art::buttonIcon(QStringLiteral("end")).pixmap(64),
                            tr("<b style='color:#ffd84a; font-size:13pt'>Week %1: %2</b><br>%3")
                                .arg(week).arg(m_view.weekEventName.toHtmlEscaped(), m_view.weekEventText.toHtmlEscaped()));
            }
        }
        m_announcedWeek = week;
    }
    showBattle(first);
    // Level-ups come after the battle, not over it: wait while the field is up,
    // the result window is open, or its animation still owes us a result.
    if (m_openResultDialogs > 0 || m_pendingResult || m_centre->currentWidget() == m_battleView) {
        m_levelUpsDeferred = true;
    } else {
        m_levelUpsDeferred = false;
        announceLevelUps(first);
    }
    // The victory screen must not cover a level-up earned in the last battle:
    // wait until the result and the level-up windows have been dealt with.
    const bool waitingForDialogs = m_openResultDialogs > 0 || m_pendingResult || m_openLevelUpDialogs > 0 ||
                                   m_centre->currentWidget() == m_battleView;
    if (m_view.gameOver && waitingForDialogs) {
        m_endPending = true;
        m_endPendingBefore = before;
    } else if (m_endPending) {
        showPendingEnd();
    } else {
        announceEnd(before);
    }
    net::timing::viewEnd();
}

void GamePage::showBattle(bool firstView) {
    const auto colourOf = [this](int owner) {
        const ViewPlayer* p = m_view.player(owner);
        return p ? QColor(p->color) : QColor("#6e5a86");  // neutral monsters: a dusky violet
    };
    if (m_view.battle.present) {
        // Let the hero walk to the enemy on the map before the battle screen appears.
        if (!firstView && m_centre->currentWidget() != m_battleView) {
            bool moving = false;
            for (const ViewHero* h : m_view.myHeroes()) moving = moving || m_map->isAnimating(h->id);
            if (moving) {
                QTimer::singleShot(60, this, [this]() { if (m_view.battle.present) showBattle(false); });
                return;
            }
        }
        // A new battle replaces anything waiting on the previous one's animation.
        if (m_resultTimer->isActive()) {
            m_resultTimer->stop();
            m_pendingResult = false;
        }
        m_battleView->setBattle(m_view.battle, colourOf(m_view.battle.sideOwner[0]), colourOf(m_view.battle.sideOwner[1]));
        m_centre->setCurrentWidget(m_battleView);
    } else if (!m_resultTimer->isActive()) {
        // The battle is over, but keep the field up while its last events play.
        if (m_centre->currentWidget() == m_battleView && m_battleView->isAnimating()) {
            m_resultElapsed = 0;
            m_resultTimer->start();
        } else if (m_centre->currentWidget() == m_battleView) {
            m_battleView->battleEnded();
            m_centre->setCurrentWidget(m_map);
        }
    }
    // The result of your newest battle (attacker or defender), once.
    if (m_view.lastBattleId > m_seenBattleId) {
        const bool fresh = !firstView;
        m_seenBattleId = m_view.lastBattleId;
        if (fresh) {
            if (m_resultTimer->isActive()) {
                // Wait for the final attack before covering it with the dialog.
                m_pendingResult = true;
                m_pendingReport = m_view.lastBattleReport;
            } else {
                announceBattleResult(m_view.lastBattleReport);
            }
        }
    }
}

void GamePage::finishBattleResult() {
    m_resultTimer->stop();
    if (m_centre->currentWidget() == m_battleView) {
        m_battleView->battleEnded();
        m_centre->setCurrentWidget(m_map);
    }
    if (m_pendingResult) {
        m_pendingResult = false;
        announceBattleResult(m_pendingReport);
    }
}

void GamePage::announceBattleResult(const QJsonObject& report) {
    const QString text = describeBattle(report);
    auto* box = new BattleResultDialog(m_content, report, m_view.you, this);
    sound::play(box->outcome() == BattleResultDialog::Outcome::Victory ? sound::Effect::Fanfare : sound::Effect::Defeat);
    log(tr("Battle result: %1").arg(text));
    // The level-up windows wait for this dialog to go away, so the result is seen
    // first, on the map. finished() fires for the OK button and for a close too.
    ++m_openResultDialogs;
    connect(box, &QDialog::finished, this, [this](int) {
        if (m_openResultDialogs > 0) --m_openResultDialogs;
        if (m_openResultDialogs == 0 && m_levelUpsDeferred && m_centre->currentWidget() != m_battleView) {
            m_levelUpsDeferred = false;
            announceLevelUps(false);
        }
        showPendingEnd();
    });
    box->show();
    box->raise();
}

void GamePage::offerToJoin(const QJsonObject& offer) {
    // Much weaker monsters would rather join than fight: the player decides.
    QStringList who;
    for (const QJsonValue& v : offer["units"].toArray()) {
        const QJsonObject u = v.toObject();
        who << QStringLiteral("%1 %2").arg(u["count"].toInt()).arg(unitName(core::UnitTypeId(u["unit"].toInt(-1))));
    }
    auto* box = new QDialog(this);
    box->setObjectName("joinOfferDialog");
    box->setWindowTitle(tr("They want to join you"));
    box->setAttribute(Qt::WA_DeleteOnClose);
    auto* v = new QVBoxLayout(box);
    auto* row = new QHBoxLayout();
    for (const QJsonValue& u : offer["units"].toArray()) {
        const core::UnitDef* def = m_content->unit(core::UnitTypeId(u.toObject()["unit"].toInt(-1)));
        auto* icon = new QLabel(box);
        icon->setPixmap(art::unitIcon(core::UnitTypeId(u.toObject()["unit"].toInt(-1)), def ? def->rank : 0, 72));
        row->addWidget(icon);
    }
    const int cost = offer["cost"].toInt();
    const int gold = m_view.resources.value(m_content->currency());
    auto* text = new QLabel(tr("<b>%1</b> are impressed by your army<br>and offer to join you for <b>%2 gold</b>%3.")
                                .arg(who.join(", ")).arg(cost)
                                .arg(gold < cost ? tr(" <span style='color:#ff6a5a'>(you have %1)</span>").arg(gold) : QString()),
                            box);
    text->setTextFormat(Qt::RichText);
    row->addWidget(text, 1);
    v->addLayout(row);
    auto* buttons = new QHBoxLayout();
    buttons->addStretch(1);
    const auto answer = [this, box](const QString& a, const QString& what) {
        return [this, box, a, what]() {
            box->close();
            send(net::msg::answerJoin, {{"answer", a}}, what);
        };
    };
    auto* accept = new QPushButton(tr("Pay %1 gold").arg(cost), box);
    accept->setObjectName("joinAccept");
    accept->setEnabled(gold >= cost);
    accept->setDefault(gold >= cost);
    auto* fight = new QPushButton(tr("Fight"), box);
    fight->setObjectName("joinFight");
    auto* leave = new QPushButton(tr("Leave them"), box);
    for (QPushButton* b : {accept, fight, leave}) {
        b->setMinimumSize(120, 38);
        buttons->addWidget(b);
    }
    v->addLayout(buttons);
    connect(accept, &QPushButton::clicked, this, answer("accept", tr("They join you")));
    connect(fight, &QPushButton::clicked, this, answer("fight", tr("Attack them")));
    connect(leave, &QPushButton::clicked, this, answer("leave", tr("Leave them be")));
    box->show();
    box->raise();
}

void GamePage::offerChest(const QJsonObject& offer) {
    // A treasure chest: the player chooses the gold or the experience.
    const int gold = offer["gold"].toInt();
    const int experience = offer["experience"].toInt();
    auto* box = new QDialog(this);
    box->setObjectName("chestOfferDialog");
    box->setWindowTitle(tr("A treasure chest"));
    box->setAttribute(Qt::WA_DeleteOnClose);
    auto* v = new QVBoxLayout(box);
    auto* row = new QHBoxLayout();
    auto* icon = new QLabel(box);
    icon->setPixmap(art::chestSprite(QString(), 96));
    row->addWidget(icon);
    auto* text = new QLabel(tr("<b>Your hero found a treasure chest.</b><br>What does he take?"), box);
    text->setTextFormat(Qt::RichText);
    row->addWidget(text, 1);
    v->addLayout(row);
    auto* buttons = new QHBoxLayout();
    buttons->addStretch(1);
    const auto answer = [this, box](const QString& choice, const QString& what) {
        return [this, box, choice, what]() {
            box->close();
            send(net::msg::answerChest, {{"choice", choice}}, what);
        };
    };
    auto* takeGold = new QPushButton(tr("Take %1 gold").arg(gold), box);
    takeGold->setObjectName("chestGold");
    takeGold->setDefault(true);
    auto* takeExperience = new QPushButton(tr("Take %1 experience").arg(experience), box);
    takeExperience->setObjectName("chestExperience");
    auto* leave = new QPushButton(tr("Leave it for later"), box);
    leave->setObjectName("chestLeave");
    for (QPushButton* b : {takeGold, takeExperience, leave}) {
        b->setMinimumSize(150, 38);
        buttons->addWidget(b);
    }
    v->addLayout(buttons);
    connect(takeGold, &QPushButton::clicked, this, answer("gold", tr("Take the gold")));
    connect(takeExperience, &QPushButton::clicked, this, answer("experience", tr("Take the experience")));
    connect(leave, &QPushButton::clicked, box, &QDialog::close);
    box->show();
    box->raise();
}

void GamePage::showGameToken() {
    // The long random secret this computer plays with on this server: it is what gets
    // the seats back, also from another computer (enter it on the start screen there).
    auto* box = new QDialog(this);
    box->setObjectName("gameTokenDialog");
    box->setWindowTitle(tr("Your game token"));
    box->setAttribute(Qt::WA_DeleteOnClose);
    auto* v = new QVBoxLayout(box);
    auto* text = new QLabel(tr("<b>This is your game token for this server.</b><br>"
                               "Keep it secret: anyone who has it can take over your seats.<br>"
                               "To play from another computer, enter it there on the start screen "
                               "(Game token). This computer keeps it in its settings."),
                            box);
    text->setWordWrap(true);
    text->setTextFormat(Qt::RichText);
    v->addWidget(text);
    auto* token = new QLineEdit(m_client->gameToken(), box);
    token->setObjectName("gameTokenEdit");
    token->setReadOnly(true);
    token->setCursorPosition(0);
    QFont mono = token->font();
    mono.setStyleHint(QFont::Monospace);
    mono.setFamily(QStringLiteral("monospace"));
    token->setFont(mono);
    v->addWidget(token);
    auto* buttons = new QHBoxLayout();
    buttons->addStretch(1);
    auto* copy = new QPushButton(tr("Copy"), box);
    copy->setObjectName("gameTokenCopy");
    auto* close = new QPushButton(tr("Close"), box);
    buttons->addWidget(copy);
    buttons->addWidget(close);
    v->addLayout(buttons);
    connect(copy, &QPushButton::clicked, box, [token, copy]() {
        QApplication::clipboard()->setText(token->text());
        copy->setText(tr("Copied"));
    });
    connect(close, &QPushButton::clicked, box, &QDialog::accept);
    box->show();
    box->raise();
}

void GamePage::showPendingEnd() {
    if (!m_endPending) return;
    if (m_openResultDialogs > 0 || m_pendingResult || m_openLevelUpDialogs > 0 ||
        m_centre->currentWidget() == m_battleView)
        return;
    m_endPending = false;
    announceEnd(m_endPendingBefore);
}

void GamePage::announceLevelUps(bool firstView) {
    // A hero who just gained a level: a fanfare and a window that says so. Level-ups
    // are mandatory and come before any other window (the next chapter waits for them).
    for (const ViewHero* h : m_view.myHeroes()) {
        const int before = m_knownPicks.value(h->id, h->pendingTraitPicks);
        m_knownPicks.insert(h->id, h->pendingTraitPicks);
        if (firstView || h->pendingTraitPicks <= before) continue;
        sound::play(sound::Effect::Fanfare);
        log(tr("%1 reached level %2: choose a trait!").arg(h->name).arg(h->level));
        const ViewPlayer* me = m_view.player(m_view.you);
        auto* box = new QDialog(this);
        box->setObjectName("levelUpDialog");
        box->setWindowTitle(tr("Level up"));
        box->setAttribute(Qt::WA_DeleteOnClose);
        box->setModal(true);
        box->setWindowFlag(Qt::WindowCloseButtonHint, false);
        box->setWindowFlag(Qt::WindowContextHelpButtonHint, false);
        auto* v = new QVBoxLayout(box);
        auto* row = new QHBoxLayout();
        auto* face = new QLabel(box);
        face->setPixmap(art::portrait(h->classId, me ? QColor(me->color) : QColor("#999999"), h->id, 96));
        row->addWidget(face);
        auto* text = new QLabel(tr("<span style='font-size:20pt; font-weight:bold; color:#ffd84a'>Level %1!</span><br>"
                                   "<b>%2</b> has grown stronger.<br>Choose which trait to improve (%3 to choose).")
                                    .arg(h->level).arg(h->name.toHtmlEscaped()).arg(h->pendingTraitPicks),
                                box);
        text->setTextFormat(Qt::RichText);
        row->addWidget(text, 1);
        v->addLayout(row);
        auto* buttons = new QHBoxLayout();
        buttons->addStretch(1);
        auto* now = new QPushButton(tr("Choose now"), box);
        now->setObjectName("levelUpChooseNow");
        now->setDefault(true);
        now->setMinimumSize(130, 38);
        buttons->addWidget(now);
        v->addLayout(buttons);
        const int id = h->id;
        ++m_openLevelUpDialogs;
        connect(box, &QDialog::finished, this, [this, id, box](int) {
            if (m_openLevelUpDialogs > 0) --m_openLevelUpDialogs;
            const ViewHero* still = m_view.hero(id);
            if (still && still->own && still->pendingTraitPicks > 0) {
                // "Choose now" opens the hero screen; wait for it to close.
                if (box->property("chooseNow").toBool()) return;
                // Mandatory: keep asking until the trait is chosen.
                if (m_heroDialog && m_heroDialog->isVisible() && m_heroDialog->heroId() == id) {
                    connect(m_heroDialog, &QDialog::finished, this, [this, id]() {
                        const ViewHero* h = m_view.hero(id);
                        if (h && h->own && h->pendingTraitPicks > 0) {
                            m_knownPicks.insert(id, 0);
                            QTimer::singleShot(0, this, [this]() { announceLevelUps(false); });
                        } else {
                            QTimer::singleShot(0, this, [this]() {
                                announceLevelUps(false);
                                showPendingEnd();
                            });
                        }
                    }, Qt::SingleShotConnection);
                    return;
                }
                m_knownPicks.insert(id, 0);
                QTimer::singleShot(0, this, [this]() { announceLevelUps(false); });
                return;
            }
            QTimer::singleShot(0, this, [this]() {
                announceLevelUps(false);
                showPendingEnd();
            });
        });
        connect(now, &QPushButton::clicked, this, [this, box, id]() {
            selectHero(id);
            m_heroDialog->showHero(m_view, id);
            connect(m_heroDialog, &QDialog::finished, this, [this, id]() {
                const ViewHero* h = m_view.hero(id);
                if (h && h->own && h->pendingTraitPicks > 0) {
                    m_knownPicks.insert(id, 0);
                    QTimer::singleShot(0, this, [this]() { announceLevelUps(false); });
                } else {
                    QTimer::singleShot(0, this, [this]() {
                        announceLevelUps(false);
                        showPendingEnd();
                    });
                }
            }, Qt::SingleShotConnection);
            box->setProperty("chooseNow", true);
            box->accept();
        });
        box->show();
        box->raise();
        return;
    }
    showPendingEnd();
}

QString GamePage::moveStopNotice(const QJsonObject& info) {
    if (info["arrived"].toBool() || info["battleStarted"].toBool()) return QString();
    if (info["spotted"].toBool())
        return tr("Enemy spotted after %1 step(s). Route kept: Enter continues.")
            .arg(info["stepsTaken"].toInt());
    if (info.contains(QStringLiteral("joinOffer")) || info.contains(QStringLiteral("chestOffer"))) return QString();
    return tr("Out of movement after %1 step(s). Route kept for tomorrow.")
        .arg(info["stepsTaken"].toInt());
}

QString GamePage::eliminationMessage(const GameView& before, const GameView& after) {
    if (after.gameOver) return {};  // the end screen tells the whole story
    const auto wasOut = [&before](int id) {
        const ViewPlayer* p = before.player(id);
        return p && p->eliminated;
    };
    QStringList others;
    bool meOut = false;
    for (const ViewPlayer& p : after.players) {
        if (!p.eliminated || wasOut(p.id)) continue;
        if (p.id == after.you) meOut = true;
        else if (before.you != 0) others << p.name;  // the first view is not a change
    }
    if (meOut) return tr("You have lost all your towns and heroes. You are out of the game.");
    if (others.isEmpty()) return {};
    if (others.size() == 1) return tr("%1 is out of the game.").arg(others.first());
    const QString names = others.size() == 2
                              ? tr("%1 and %2").arg(others[0], others[1])
                              : tr("%1 and %2").arg(others.mid(0, others.size() - 1).join(QStringLiteral(", ")), others.last());
    return tr("%1 are out of the game.").arg(names);
}

void GamePage::announceEnd(const GameView& before) {
    const ViewPlayer* me = m_view.player(m_view.you);
    const bool iWon = me && m_view.winnerTeam == me->team;
    const int nextChapter = m_view.campaign.value(QStringLiteral("nextChapter")).toInt();
    const bool canContinue = iWon && nextChapter > 0 && m_client->isHost();
    QString text = eliminationMessage(before, m_view);
    if (m_view.gameOver && !m_announcedGameOver) {
        m_announcedGameOver = true;
        text = iWon ? tr("Victory! Your team has won the game.")
                    : tr("Game over. Your team has lost.");
        if (!m_view.campaign.isEmpty()) {
            const bool won = m_view.campaign["result"].toString() == "won";
            const int chapter = m_view.campaign["chapter"].toInt(), chapters = m_view.campaign["chapters"].toInt();
            text += QStringLiteral("\n\n") +
                    (won ? (canContinue ? tr("Chapter %1 of %2 is won. Press Continue to take your best hero into chapter %3.")
                                              .arg(chapter).arg(chapters).arg(nextChapter)
                                        : chapter < chapters ? tr("Chapter %1 of %2 is won. Your best hero continues in the next "
                                                                 "chapter; the host can choose the campaign in the lobby again.")
                                              .arg(chapter).arg(chapters)
                                        : tr("The campaign is won!"))
                         : tr("Choose the campaign in the lobby to try this chapter again."));
            // Each won chapter reveals its story beat; the last one reveals the epilogue.
            if (won) {
                const QString story = m_view.campaign.value(QStringLiteral("story")).toString();
                if (!story.isEmpty()) text += QStringLiteral("\n\n") + story;
                if (chapter >= chapters) {
                    const QString epilogue = m_view.campaign.value(QStringLiteral("epilogue")).toString();
                    if (!epilogue.isEmpty()) text += QStringLiteral("\n\n") + epilogue;
                }
            }
        }
    }
    if (text.isEmpty()) return;
    const bool meOut = me && me->eliminated && !m_view.gameOver;
    const QString title = (m_view.gameOver || meOut) ? tr("Game over") : tr("A player is out");
    sound::play(text.startsWith(tr("Victory")) ? sound::Effect::Fanfare : sound::Effect::Defeat);
    log(text);
    if (m_view.gameOver) {  // the end screen: who won and how it went
        auto* end = new GameOverDialog(m_view, text, this, canContinue);
        end->setAttribute(Qt::WA_DeleteOnClose);
        end->setModal(false);
        connect(end, &GameOverDialog::continueCampaign, this, [this]() { m_client->continueCampaign(); });
        end->show();
        return;
    }
    auto* box = new QMessageBox(QMessageBox::Information, title, text, QMessageBox::Ok, this);
    box->setAttribute(Qt::WA_DeleteOnClose);
    makeSingleAnswerDismissable(box);
    box->setModal(false);
    box->show();
}

// Objects you saw stay on the map, as last seen, while their tile is out of sight.
// What is in sight is always the truth: something gone from there is forgotten.
void GamePage::rememberObjects(GameView* view) {
    const auto keep = [view](auto& memory, auto& now) {
        auto merged = now;
        for (const auto& old : memory) {
            bool present = false;
            for (const auto& n : now) present = present || n.id == old.id;
            if (!present && view->known(old.pos) && !view->inSight(old.pos)) merged.append(old);
        }
        now = merged;
        memory = merged;
    };
    Memory& m = m_memory[view->you];
    keep(m.towns, view->towns);
    keep(m.mines, view->mines);
    keep(m.dwellings, view->dwellings);
    keep(m.objects, view->objects);
}

// A hero seen now may have been out of sight earlier. Hand his last seen tile to
// the map so it can show the walk back in, then remember where he stands today.
void GamePage::rememberHeroes(GameView* view) {
    Memory& m = m_memory[view->you];
    view->heroMemory = m.heroPositions;
    for (const ViewHero& h : view->heroes) m.heroPositions.insert(h.id, h.pos);
}

void GamePage::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    if (m_curtain) m_curtain->setGeometry(rect());
}

void GamePage::showHandover(const QString& name, const QColor& colour) {
    // A curtain over the whole game: the next player clicks when the previous one
    // has looked away.
    if (!m_curtain) {
        m_curtain = new QWidget(this);
        m_curtain->setObjectName("handoverCurtain");
        m_curtain->setAutoFillBackground(true);
        auto* v = new QVBoxLayout(m_curtain);
        v->addStretch(1);
        auto* label = new QLabel(m_curtain);
        label->setObjectName("handoverText");
        label->setAlignment(Qt::AlignCenter);
        label->setTextFormat(Qt::RichText);
        v->addWidget(label);
        auto* go = new QPushButton(m_curtain);
        go->setObjectName("handoverButton");
        go->setMinimumSize(260, 50);
        auto* row = new QHBoxLayout();
        row->addStretch(1);
        row->addWidget(go);
        row->addStretch(1);
        v->addLayout(row);
        v->addStretch(1);
        connect(go, &QPushButton::clicked, m_curtain, &QWidget::hide);
    }
    m_curtain->setStyleSheet(QStringLiteral("QWidget#handoverCurtain { background-color: qlineargradient(x1:0, y1:0, x2:0, y2:1, "
                                            "stop:0 #1d1610, stop:1 %1); }").arg(colour.darker(250).name()));
    m_curtain->findChild<QLabel*>("handoverText")
        ->setText(tr("<span style='font-size:28pt; font-weight:bold; color:%1'>%2</span><br><br>"
                     "<span style='font-size:13pt'>It is your turn. The others look away, please.</span>")
                      .arg(colour.lighter(130).name(), name.toHtmlEscaped()));
    m_curtain->findChild<QPushButton*>("handoverButton")->setText(tr("I am %1: start my turn").arg(name));
    m_curtain->setGeometry(rect());
    m_curtain->show();
    m_curtain->raise();
}

void GamePage::showHelp() {
    auto* dialog = findChild<HelpDialog*>();
    if (!dialog) dialog = new HelpDialog(this);
    dialog->show();
    dialog->raise();
    dialog->activateWindow();
}

void GamePage::showGoal() {
    const QString goal = m_view.victory.isEmpty() ? tr("defeat everyone") : m_view.victory.toHtmlEscaped();
    const QString lose = m_view.defeat.isEmpty() ? tr("lose all your towns and heroes") : m_view.defeat.toHtmlEscaped();
    QString text = tr("<b>Goal:</b> %1<br><b>Defeat:</b> %2").arg(goal, lose);
    if (!m_view.campaign.isEmpty()) {
        const QJsonObject campaign = m_view.campaign;
        const int chapter = campaign.value(QStringLiteral("chapter")).toInt();
        QString heading = tr("<b>%1</b> - chapter %2 of %3")
                              .arg(campaign.value(QStringLiteral("name")).toString().toHtmlEscaped())
                              .arg(chapter)
                              .arg(campaign.value(QStringLiteral("chapters")).toInt());
        const QString title = campaign.value(QStringLiteral("title")).toString();
        if (!title.isEmpty()) heading += QStringLiteral(" &mdash; ") + title.toHtmlEscaped();
        text.prepend(heading + QStringLiteral("<br>"));
        // The legacy intro frames the story before the first chapter.
        if (chapter == 1) {
            const QString intro = campaign.value(QStringLiteral("intro")).toString();
            if (!intro.isEmpty())
                text.prepend(QStringLiteral("<i>") + intro.toHtmlEscaped() + QStringLiteral("</i><hr>"));
        }
        const QJsonArray spells = campaign.value(QStringLiteral("spells")).toArray();
        if (!spells.isEmpty()) {
            QStringList names;
            for (const QJsonValue& s : spells) names << s.toString();
            text += QStringLiteral("<br><b>Learned so far:</b> ") + names.join(QStringLiteral(", ")).toHtmlEscaped();
        }
    }
    if (!m_view.intro.isEmpty()) text += QStringLiteral("<hr>") + m_view.intro;
    QMessageBox box(QMessageBox::Information, tr("Scenario goal"), text, QMessageBox::Ok, this);
    box.setTextFormat(Qt::RichText);
    box.setObjectName(QStringLiteral("goalDialog"));
    makeSingleAnswerDismissable(&box);
    box.exec();
}

void GamePage::leaveGame() {
    if (!m_client->isHost()) return;  // the shared game can only be ended by its host
    QMessageBox box(QMessageBox::Question, tr("Leave game"),
                    tr("Abandon the current game without saving? The lobby is reset and everyone returns to game setup."),
                    QMessageBox::No | QMessageBox::Yes, this);
    box.setDefaultButton(QMessageBox::No);
    box.setButtonText(QMessageBox::Yes, tr("Yes, abandon and reset"));
    box.setButtonText(QMessageBox::No, tr("No, keep playing"));
    box.setObjectName(QStringLiteral("leaveGameDialog"));
    if (box.exec() == QMessageBox::Yes) m_client->abandonGame();
}

void GamePage::openMarket() {
    if (!m_market) {
        m_market = new MarketDialog(m_content, this);
        connect(m_market, &MarketDialog::commandRequested, this,
                [this](const QString& type, const QJsonObject& body, const QString& what) { send(type, body, what); });
    }
    m_market->setView(m_view);
    m_market->show();
    m_market->raise();
}

void GamePage::selectTown(int id) {
    const ViewTown* t = m_view.town(id);
    if (!t) return;
    m_selectedTown = id;
    m_map->centerOn(t->pos);
    m_miniMap->setVisibleTiles(m_map->visibleTiles());
    for (int i = 0; i < m_townList->count(); ++i)
        if (m_townList->item(i)->data(Qt::UserRole).toInt() == id) m_townList->setCurrentRow(i);
}

void GamePage::saveGame() {
    // Ctrl+S and the Game menu share this path, so both open the same dialog.
    SaveGameDialog dialog(tr("day%1").arg(m_view.day), this);
    if (dialog.exec() == QDialog::Accepted && !dialog.name().isEmpty())
        send(net::msg::saveGame, {{"name", dialog.name()}}, tr("Save"));
}

void GamePage::loadGame() {
    if (!m_client->isHost() || m_loadListSeq) return;  // the server only lets the host replace a game
    if (m_view.battle.present || m_view.battleInProgress) return;
    m_loadListSeq = m_client->listSaves();
}

void GamePage::showLoadDialog(const QJsonArray& games) {
    if (games.isEmpty()) {
        QMessageBox box(QMessageBox::Information, tr("Load game"), tr("There are no saved games on the server."),
                        QMessageBox::Ok, this);
        box.setObjectName(QStringLiteral("noSavedGamesDialog"));
        makeSingleAnswerDismissable(&box);
        box.exec();
        return;
    }
    LoadDialog dialog(games, this);
    if (dialog.exec() == QDialog::Accepted && !dialog.chosen().isEmpty()) m_client->loadGame(dialog.chosen());
}

void GamePage::openNextTownToBuild() {
    // Only while it is your turn and nothing else is going on (like E).
    if (!m_view.isMyTurn() || m_view.gameOver || m_view.battle.present || m_view.battleInProgress) return;
    if (const int id = m_view.nextTownToBuild(m_selectedTown)) {
        selectTown(id);
        m_townDialog->showTown(m_view, id);  // opens on the Buildings tab
        return;
    }
    const QList<const ViewTown*> towns = m_view.myTowns();
    bool allBuilt = !towns.isEmpty();
    for (const ViewTown* t : towns) allBuilt = allBuilt && t->lastBuildDay == m_view.day;
    QString why = tr("They need more resources or an earlier building first.");
    if (towns.isEmpty())
        why = tr("You have no towns yet.");
    else if (allBuilt)
        why = tr("Every town has built today; the next building can come tomorrow.");
    Toast::show(this, art::buttonIcon(QStringLiteral("build")).pixmap(64),
                tr("<b style='color:#ffd84a'>No town can build today</b><br>%1").arg(why));
}

void GamePage::selectNextHero() {
    // The next hero who can still walk today (if nobody can, simply the next one).
    const QList<const ViewHero*> heroes = m_view.myHeroes();
    if (heroes.isEmpty()) return;
    int current = -1;
    for (int i = 0; i < heroes.size(); ++i)
        if (heroes[i]->id == m_selectedHero) current = i;
    int index = (current + 1) % heroes.size();
    for (int step = 1; step <= heroes.size(); ++step) {
        const int i = (current + step) % heroes.size();
        if (heroes[i]->movementPoints >= 100) {
            index = i;
            break;
        }
    }
    selectHero(heroes[index]->id);
    m_map->centerOn(heroes[index]->pos);
}

void GamePage::updateStatus() {
    m_resources->setView(m_view);
    const ViewPlayer* current = m_view.player(m_view.currentPlayer);
    const QString campaign = m_view.campaign.isEmpty() ? QString()
        : tr(" &nbsp;&mdash;&nbsp; %1, chapter %2/%3").arg(m_view.campaign["name"].toString())
              .arg(m_view.campaign["chapter"].toInt()).arg(m_view.campaign["chapters"].toInt());
    // Where in the week we are: the bar across the window shows it.
    m_week->setDay(m_view.day, m_view.victory);
    m_status->setToolTip(tr("Day %1 of the week %2. Towns and dwellings get new units at the start of each week.<br>Goal: %3")
                             .arg((m_view.day - 1) % 7 + 1).arg((m_view.day - 1) / 7 + 1).arg(m_view.victory));
    m_status->setText(tr("<b>Day %1</b> &nbsp;(%3) &nbsp;&mdash;&nbsp; %2%4")
                          .arg(m_view.day)
                          .arg(m_view.isMyTurn() ? tr("<b>your turn</b>")
                          : current && current->away ? tr("waiting for %1 (not connected: the game goes on when they come back)").arg(current->name)
                                                     : tr("waiting for %1").arg(current ? current->name : "?"))
                          .arg(m_view.difficulty.isEmpty() ? tr("normal") : m_view.difficulty)
                          .arg(campaign));
    const bool myTurn = m_view.isMyTurn();
    const bool free = myTurn && !m_view.gameOver && !m_view.battle.present && !m_view.battleInProgress;
    for (QPushButton* b : {m_endTurn, m_buildAndBuy, m_buyAll, m_sendUnits, m_castSpell}) b->setEnabled(free);
    // Build, then buy: only while some town of yours has not built today.
    bool canStillBuild = false;
    for (const ViewTown* t : m_view.myTowns()) canStillBuild = canStillBuild || t->lastBuildDay != m_view.day;
    m_buildAndBuy->setEnabled(free && canStillBuild);
    m_buildAndBuy->setToolTip(canStillBuild ? tr("Builds the best building in each town (trading if needed), then buys all units")
                                            : tr("Every town has built today; use Buy all units"));
    // A live clue on this button: how many units wait on the map, and where they go.
    int waiting = 0;
    int sources = 0;
    for (const ViewDwelling& d : m_view.dwellings) {
        if (d.owner != m_view.you || d.available <= 0) continue;
        waiting += d.available;
        ++sources;
    }
    m_sendUnits->setToolTip(
        waiting > 0 ? tr("%1 units wait in %2 of your dwellings on the map. Bring them home to move them to your "
                         "nearest town, where you can buy them for gold; nothing is bought yet.")
                          .arg(waiting).arg(sources)
                    : tr("No units wait in your dwellings on the map. They arrive at the start of each week; "
                         "Bring them home moves them to your nearest town, where you can buy them for gold."));
    m_save->setEnabled(!m_view.battle.present && !m_view.battleInProgress && !m_view.gameOver);
    // Loading is a host action, and stays available on the victory/defeat screen.
    m_load->setEnabled(m_client->isHost() && !m_view.battle.present && !m_view.battleInProgress);
    if (m_leave) m_leave->setEnabled(m_client->isHost());
    updateEndTurnHighlight();

    m_townList->clear();
    for (const ViewTown* t : m_view.myTowns()) {
        // A building you could build now that shuts out a rival: the town needs your choice.
        bool choice = false;
        for (const BuildOption& b : t->buildOptions) {
            const core::BuildingDef* def = m_content->building(b.id);
            if (!def || !b.why.isEmpty()) continue;
            bool rival = !def->excludes.isEmpty();
            for (const core::BuildingDef& other : m_content->buildings()) rival = rival || other.excludes.contains(def->id);
            choice = choice || rival;
        }
        const QString text = QStringLiteral("%1 (%2, %3)%4").arg(t->name).arg(t->pos.x).arg(t->pos.y)
                                 .arg(choice ? tr("  \u2605 choose a building") : QString());
        auto* item = new QListWidgetItem(text, m_townList);
        item->setData(Qt::UserRole, t->id);
        if (t->id == m_selectedTown) m_townList->setCurrentItem(item);
        if (choice) item->setToolTip(tr("Auto-build leaves choices to you: open the town and pick one"));
    }
}

void GamePage::updateHeroPanel() {
    m_heroCombo->blockSignals(true);
    m_heroCombo->clear();
    for (const ViewHero* h : m_view.myHeroes()) m_heroCombo->addItem(h->name, h->id);
    const int index = m_heroCombo->findData(m_selectedHero);
    if (index >= 0) m_heroCombo->setCurrentIndex(index);
    m_heroCombo->blockSignals(false);

    const ViewHero* h = m_view.hero(m_selectedHero);
    if (!h) {
        m_heroInfo->setText(tr("No hero."));
        m_heroPanel->setHero(m_view, 0);
        m_levelUp->setVisible(false);
        return;
    }
    m_heroPanel->setHero(m_view, h->id);
    QStringList lines;
    QStringList spellNames;
    for (const core::SpellId id : h->spells) {
        const core::SpellDef* s = m_content->spell(id);
        spellNames << (s ? s->name : QString());
    }
    lines << tr("Spells: %1").arg(spellNames.isEmpty() ? tr("none") : spellNames.join(", "));
    if (!h->artifacts.isEmpty()) {
        QStringList names;
        for (const core::ArtifactId id : h->artifacts) {
            const core::ArtifactDef* a = m_content->artifact(id);
            names << (a ? QStringLiteral("%1 (%2)").arg(a->name, a->description) : QString());
        }
        lines << tr("Artifacts: %1").arg(names.join(", "));
    }
    m_heroInfo->setText(lines.join("<br>"));
    bool adventureSpell = false;
    for (const core::SpellId id : h->spells) {
        const core::SpellDef* s = m_content->spell(id);
        adventureSpell = adventureSpell || (s && s->scope == core::SpellDef::Scope::Adventure);
    }
    m_castSpell->setVisible(adventureSpell);
    m_levelUp->setVisible(h->pendingTraitPicks > 0);
    m_levelUp->setText(tr("\u2605 Level %1! Choose a trait (%2) \u2605").arg(h->level).arg(h->pendingTraitPicks));
}

void GamePage::castAdventureSpell() {
    const ViewHero* h = m_view.hero(m_selectedHero);
    if (!h) return;
    QList<SpellBook::Entry> entries;
    for (const core::SpellId id : h->spells) {
        const core::SpellDef* s = m_content->spell(id);
        if (!s || s->scope != core::SpellDef::Scope::Adventure) continue;
        entries.append({id, h->spellPoints >= s->cost, tr("Needs %1 spell points").arg(s->cost)});
    }
    if (entries.isEmpty()) return;
    const core::SpellId chosen = SpellBook::chooseSpell(m_content, entries, tr("%1's spell book").arg(h->name), this);
    if (chosen.isValid()) send(net::msg::castSpell, {{"hero", h->id}, {"spell", chosen.index()}}, tr("Cast %1").arg(m_content->spell(chosen)->name));
}

void GamePage::selectHero(int id) {
    m_selectedHero = id;
    m_map->setSelectedHero(id);
    const auto r = m_routes.constFind(id);
    m_map->setRoute(r == m_routes.cend() ? std::nullopt : std::optional<core::Pos>(*r));
    updateHeroPanel();
    const ViewHero* h = m_view.hero(id);
    if (h) m_map->centerOn(h->pos);
}

void GamePage::onTileClicked(core::Pos tile) {
    const ViewHero* at = m_view.heroAt(tile);
    if (at && at->owner == m_view.you) {
        // Your other hero right next to the selected one: they meet (swap units and artifacts).
        const ViewHero* sel = m_view.hero(m_selectedHero);
        if (sel && sel->id != at->id && std::max(std::abs(sel->pos.x - at->pos.x), std::abs(sel->pos.y - at->pos.y)) == 1)
            return m_meetDialog->showMeeting(m_view, sel->id, at->id);
        selectHero(at->id);
        return;
    }
    if (!m_selectedHero) return;
    if (const ViewTown* t = m_view.townCovering(tile)) tile = t->pos;  // walls lead to the gate
    // A click plots the route; double click or Enter walks it.
    m_routes.insert(m_selectedHero, tile);
    m_map->setRoute(tile);
}

void GamePage::goAlongRoute() {
    if (!m_selectedHero) return;
    const auto it = m_routes.constFind(m_selectedHero);
    if (it == m_routes.cend()) {
        log(tr("Click a tile to plot the route first."));
        return;
    }
    if (!m_view.isMyTurn()) {
        log(tr("It is not your turn."));
        return;
    }
    send(net::msg::moveHero, {{"hero", m_selectedHero}, {"x", it->x}, {"y", it->y}}, tr("Move"));
}

void GamePage::syncRoutes() {
    QSet<int> alive;
    for (const ViewHero* h : m_view.myHeroes()) {
        alive.insert(h->id);
        const std::optional<core::Pos> dest = h->destination;
        if (!m_serverRoutes.contains(h->id) || m_serverRoutes.value(h->id) != dest) {
            m_serverRoutes.insert(h->id, dest);
            if (dest) m_routes.insert(h->id, *dest);
            else m_routes.remove(h->id);
        }
        if (m_routes.contains(h->id) && m_routes.value(h->id) == h->pos) m_routes.remove(h->id);
    }
    for (auto it = m_routes.begin(); it != m_routes.end();) it = alive.contains(it.key()) ? std::next(it) : m_routes.erase(it);
    const auto r = m_routes.constFind(m_selectedHero);
    m_map->setRoute(r == m_routes.cend() ? std::nullopt : std::optional<core::Pos>(*r));
}

bool GamePage::anyHeroCanMove() const {
    for (const ViewHero* h : m_view.myHeroes()) {
        MovePlanner planner;
        planner.prepare(m_view, *m_content, h->id);
        if (!planner.reachableToday().isEmpty()) return true;
    }
    return false;
}

void GamePage::updateEndTurnHighlight() {
    // Nothing left to move: the End turn button glows and pulses.
    const bool ready = m_endTurn->isEnabled() && !anyHeroCanMove();
    m_endTurn->setText(ready ? tr("End turn  \u25B6") : tr("End turn"));
    m_endTurn->setToolTip(ready ? tr("No hero can move any more today: end your turn (E)") : tr("End your turn (E)"));
    if (ready != m_endTurn->property("ready").toBool()) {
        m_endTurn->setProperty("ready", ready);
        m_endTurn->setProperty("pulse", false);
        m_pulseOn = false;
        m_endTurn->style()->unpolish(m_endTurn);
        m_endTurn->style()->polish(m_endTurn);
    }
    if (ready && !m_pulse->isActive()) m_pulse->start();
    if (!ready) m_pulse->stop();
}

void GamePage::onTileRightClicked(core::Pos tile) {
    // Your town: open it. Anything else: say what it is right away.
    const ViewTown* t = m_view.townCovering(tile);
    if (t && t->mine) return m_townDialog->showTown(m_view, t->id);
    const QString text = m_map->describeTile(tile);
    if (!text.isEmpty()) QToolTip::showText(QCursor::pos(), text, m_map);
}

QString GamePage::describeBattle(const QJsonObject& b) const {
    const auto losses = [this](const QJsonObject& side) {
        QStringList parts;
        const QJsonObject l = side["losses"].toObject();
        for (auto it = l.begin(); it != l.end(); ++it) parts << QStringLiteral("%1 %2").arg(it.value().toInt()).arg(unitName(core::UnitTypeId(it.key().toInt())));
        return parts.isEmpty() ? tr("nothing") : parts.join(", ");
    };
    // Seen from your side (you may have attacked or defended).
    const bool attacker = b["attacker"].toObject()["owner"].toInt() == m_view.you;
    const QJsonObject me = b[attacker ? "attacker" : "defender"].toObject();
    const QJsonObject them = b[attacker ? "defender" : "attacker"].toObject();
    const QString outcome = b["outcome"].toString();
    const bool won = outcome == (attacker ? "attacker" : "defender");
    QString text = outcome == "draw" ? tr("battle undecided") : won ? tr("battle won") : tr("battle lost");
    if (!attacker) text = tr("you were attacked: ") + text;
    text += tr(" after %1 rounds (you lost %2; the enemy lost %3)")
                .arg(b["rounds"].toInt())
                .arg(losses(me), losses(them));
    if (won && b["experience"].toInt() > 0) text += tr(", %1 experience").arg(b["experience"].toInt());
    if (won && b["levelsGained"].toInt() > 0) text += tr(", level up!");
    if (b["loserHeroKilled"].toBool()) text += won ? tr(", the enemy hero fell") : tr(", your hero fell");
    if (b["retreated"].toBool())
        text += won ? tr(", the enemy fled")
                    : b.contains("retreatedTo") ? tr(", your hero escaped to %1").arg(b["retreatedTo"].toString()) : tr(", your hero escaped");
    if (b["surrendered"].toBool())
        text += won ? tr(", the enemy surrendered and paid %1 gold").arg(b["surrenderGold"].toInt())
                    : tr(", you surrendered and paid %1 gold").arg(b["surrenderGold"].toInt());
    return text;
}

QString GamePage::describeBattleEvents(const QJsonArray& events) const {
    QStringList lines;
    const auto name = [this](int id) {
        const ViewBattleUnit* u = m_view.battle.unit(id);
        if (!u) return tr("a stack");
        return QStringLiteral("%1%2").arg(u->side == m_view.battle.yourSide ? tr("your ") : tr("enemy "), unitName(u->unit));
    };
    for (const QJsonValue& v : events) {
        const QJsonObject e = v.toObject();
        const QString type = e["type"].toString();
        if (type == "attack" || type == "shoot" || type == "retaliate") {
            const QString verb = type == "attack" ? tr("attacks") : type == "shoot" ? tr("shoots") : tr("strikes back at");
            lines << tr("%1 %2 %3: %4 damage, %5 killed%6")
                         .arg(name(e["unit"].toInt()), verb, name(e["target"].toInt()))
                         .arg(e["damage"].toInt())
                         .arg(e["killed"].toInt())
                         .arg(e["lucky"].toBool() ? tr(" (lucky strike!)") : QString());
        } else if (type == "cast") {
            const core::SpellDef* s = m_content->spell(core::SpellId(e["spell"].toInt(-1)));
            const QString caster = e["unit"].toInt() > 0 ? name(e["unit"].toInt())
                                   : e["side"].toInt() == m_view.battle.yourSide ? tr("your hero") : tr("the enemy hero");
            lines << tr("%1 casts %2 on %3%4").arg(caster, s ? s->name : e["spell"].toString(), name(e["target"].toInt()),
                                                         e["damage"].toInt() > 0 ? tr(" (%1)").arg(e["damage"].toInt()) : QString());
        } else if (type == "move") {
            lines << tr("%1 moves").arg(name(e["unit"].toInt()));
        } else if (type == "morale") {
            lines << tr("%1 is inspired and acts again").arg(name(e["unit"].toInt()));
        } else if (type == "falter") {
            lines << tr("%1 falters (bad morale)").arg(name(e["unit"].toInt()));
        } else if (type == "wait") {
            lines << tr("%1 waits").arg(name(e["unit"].toInt()));
        } else if (type == "retreat") {
            lines << tr("you retreat");
        } else if (type == "defend") {
            lines << tr("%1 defends").arg(name(e["unit"].toInt()));
        } else if (type == "round") {
            lines << tr("round %1").arg(e["round"].toInt());
        }
    }
    return lines.join("; ");
}

QString GamePage::describeResult(const QString& type, const QJsonObject& info) const {
    if (type == net::msg::moveHero && info.contains("joinOffer")) return tr("monsters offer to join you");
    if (type == net::msg::moveHero && info.contains("chestOffer")) return tr("a treasure chest: choose gold or experience");
    if (type == net::msg::answerChest && info["took"].toString() == "gold") return tr("you take %1 gold").arg(info["gold"].toInt());
    if (type == net::msg::answerChest && info["took"].toString() == "experience")
        return tr("you take %1 experience").arg(info["experience"].toInt());
    if (type == net::msg::moveHero && info["foundExperience"].toInt() > 0)
        return tr("opened a chest: %1 experience").arg(info["foundExperience"].toInt());
    if (type == net::msg::answerJoin && info["joined"].toBool()) return tr("they joined your army");
    if (type == net::msg::answerJoin && info["left"].toBool()) return tr("you leave them be");
    if (type == net::msg::moveHero && info["joined"].toBool()) return tr("monsters joined");
    if (type == net::msg::moveHero && info["ambushed"].toBool() && info["battleStarted"].toBool())
        return tr("you came too close: they attack! (zone of control)");
    if (type == net::msg::moveHero && info["battleStarted"].toBool()) return tr("a battle begins!");
    if (type == net::msg::moveHero && info["landed"].toBool()) return tr("landed (that ends the day's movement)");
    if (type == net::msg::buyBoat) return tr("the hero boards the boat; click the water to sail, the shore to land");
    if (type == net::msg::moveHero) {
        // Only what the map does not show by itself is written down.
        QString text = info["arrived"].toBool() ? QString()
                       : info["ambushed"].toBool() ? tr("ambushed after %1 steps (zone of control)").arg(info["stepsTaken"].toInt())
                       : info["spotted"].toBool() ? tr("stopped after %1 steps: an enemy came into sight. Look before you go on (Enter continues)").arg(info["stepsTaken"].toInt())
                       : tr("out of movement; the route is kept for tomorrow");
        const auto add = [&text](const QString& more) { text += (text.isEmpty() ? QString() : QStringLiteral(", ")) + more; };
        if (info.contains("capturedMine")) add(tr("captured a mine"));
        if (info.contains("capturedTown")) add(tr("captured a town"));
        if (info.contains("capturedDwelling")) add(tr("captured a dwelling"));
        if (info.contains("foundResources")) {
            QStringList parts;
            for (const auto [r, amount] : core::amountsFromJson(info["foundResources"].toArray(), core::ResourceAmounts::kMax))
                parts << QStringLiteral("%1 %2").arg(amount).arg(m_content->resource(r).name.toLower());
            add(tr("found %1").arg(parts.join(", ")));
        }
        for (const QJsonValue& v : info["foundArtifacts"].toArray()) {
            const core::ArtifactDef* a = m_content->artifact(core::ArtifactId(v.toInt(-1)));
            add(tr("found the %1!").arg(a ? a->name : QStringLiteral("?")));
        }
        if (info.contains("learnedSpells")) {
            QStringList names;
            for (const QJsonValue& v : info["learnedSpells"].toArray()) {
                const core::SpellDef* s = m_content->spell(core::SpellId(v.toInt(-1)));
                names << (s ? s->name : QString());
            }
            add(tr("learned %1").arg(names.join(", ")));
        }
        for (const QJsonValue& v : info["battles"].toArray()) add(describeBattle(v.toObject()));
        return text;
    }
    if (type == net::msg::endTurn) return QString();  // "Day n: your turn." says it
    // Battle steps are seen on the field; the result comes in its own window.
    if (type == net::msg::battleAction) return QString();
    if (type == net::msg::saveGame) return tr("saved as \"%1\" on the server").arg(info["name"].toString());
    if (type == net::msg::buyAllUnits || (type == net::msg::recruit && info.contains("count"))) {
        const int n = type == net::msg::recruit ? info["count"].toInt() : info["unitsBought"].toInt();
        return n ? tr("bought %1 units").arg(n) : tr("nothing to buy");
    }
    if (type == net::msg::autoBuild || type == net::msg::buildThenBuy) {
        const QJsonObject build = type == net::msg::buildThenBuy ? info["build"].toObject() : info;
        QStringList parts;
        for (const QJsonValue& v : build["built"].toArray()) {
            const core::BuildingDef* b = m_content->building(core::BuildingTypeId(v.toObject()["building"].toInt(-1)));
            const ViewTown* t = m_view.town(v.toObject()["town"].toInt());
            parts << tr("built %1 in %2").arg(b ? b->name : "?", t ? t->name : "?");
        }
        if (parts.isEmpty()) parts << tr("nothing to build");
        const QJsonArray choices = build["needsChoice"].toArray();
        if (!choices.isEmpty()) parts << tr("%1 town(s) need a building choice from you").arg(choices.size());
        if (type == net::msg::buildThenBuy) parts << tr("bought %1 units").arg(info["buy"].toObject()["unitsBought"].toInt());
        return parts.join("; ");
    }
    if (type == net::msg::sendDwellingUnits) return tr("%1 units sent").arg(info["unitsSent"].toInt());
    return QString();  // done as asked: nothing to tell
}

}  // namespace kot::client
