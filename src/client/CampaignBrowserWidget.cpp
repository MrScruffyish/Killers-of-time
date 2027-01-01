#include "client/CampaignBrowserWidget.h"

#include <QAbstractItemView>
#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSplitter>
#include <QTableWidget>
#include <QTableWidgetItem>
#include <QVBoxLayout>
#include <algorithm>

namespace kot::client {

namespace {
// Progress "next" is the zero-based chapter the campaign would start at; once it
// reaches the chapter count, every chapter has been won.
bool campaignCompleted(int next, int chapters) { return chapters > 0 && next >= chapters; }
}  // namespace

bool CampaignBrowserWidget::hasPlayableSave(const QJsonArray& games) {
    for (const QJsonValue& value : games) {
        const QJsonObject game = value.toObject();
        if (!game["name"].toString().isEmpty() && game["status"].toString() != QLatin1String("incompatible")) return true;
    }
    return false;
}

CampaignBrowserWidget::CampaignBrowserWidget(const QJsonArray& campaigns, const QString& currentId, QWidget* parent)
    : QWidget(parent), m_chosen(currentId) {
    setObjectName(QStringLiteral("campaignBrowser"));
    setMinimumHeight(360);

    auto* top = new QHBoxLayout();
    top->addWidget(new QLabel(tr("Search"), this));
    m_filter = new QLineEdit(this);
    m_filter->setObjectName(QStringLiteral("campaignFilter"));
    m_filter->setPlaceholderText(tr("Name, description or chapter..."));
    top->addWidget(m_filter, 1);
    top->addWidget(new QLabel(tr("Sort"), this));
    m_sort = new QComboBox(this);
    m_sort->setObjectName(QStringLiteral("campaignSort"));
    m_sort->addItem(tr("Name"), 0);
    m_sort->addItem(tr("Most chapters"), 1);
    m_sort->addItem(tr("Largest map"), 2);
    m_sort->addItem(tr("Smallest map"), 3);
    top->addWidget(m_sort);

    m_table = new QTableWidget(this);
    m_table->setObjectName(QStringLiteral("campaignList"));
    m_table->setColumnCount(4);
    m_table->setHorizontalHeaderLabels({tr("Campaign"), tr("Chapters"), tr("Average map"), tr("Progress")});
    // No stretching: the table is only as wide as its text, so the details panel gets
    // the rest of the window. fitColumns() adds a small readability margin.
    for (int column = 0; column < m_table->columnCount(); ++column)
        m_table->horizontalHeader()->setSectionResizeMode(column, QHeaderView::Interactive);
    m_table->verticalHeader()->setVisible(false);
    m_table->setShowGrid(false);
    m_table->setAlternatingRowColors(true);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);

    auto* detailsScroll = new QScrollArea(this);
    detailsScroll->setWidgetResizable(true);
    detailsScroll->setFrameShape(QFrame::NoFrame);
    m_details = new QLabel(detailsScroll);
    m_details->setObjectName(QStringLiteral("campaignDetails"));
    m_details->setWordWrap(true);
    m_details->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    m_details->setMargin(6);
    detailsScroll->setWidget(m_details);

    auto* split = new QSplitter(Qt::Horizontal, this);
    split->setObjectName(QStringLiteral("campaignSplit"));
    split->addWidget(m_table);
    split->addWidget(detailsScroll);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 2);

    auto* buttons = new QHBoxLayout();
    m_continue = new QPushButton(tr("Continue from last saved"), this);
    m_continue->setObjectName(QStringLiteral("campaignContinueButton"));
    m_start = new QPushButton(tr("Start from beginning"), this);
    m_start->setObjectName(QStringLiteral("campaignStartButton"));
    m_start->setDefault(true);
    buttons->addStretch(1);
    for (QPushButton* button : {m_continue, m_start}) {
        button->setMinimumHeight(36);
        buttons->addWidget(button);
    }

    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addLayout(top);
    layout->addWidget(split, 1);
    layout->addLayout(buttons);

    connect(m_filter, &QLineEdit::textChanged, this, &CampaignBrowserWidget::rebuildList);
    connect(m_sort, &QComboBox::currentIndexChanged, this, &CampaignBrowserWidget::rebuildList);
    connect(m_table, &QTableWidget::currentItemChanged, this, &CampaignBrowserWidget::selectionChanged);
    connect(m_table, &QTableWidget::cellDoubleClicked, this, [this]() {
        if (m_start->isEnabled()) m_start->click();
    });
    connect(m_start, &QPushButton::clicked, this, [this]() {
        if (m_chosen.isEmpty()) return;
        m_action = Action::StartBeginning;
        emit actionChosen(m_action, m_chosen);
    });
    connect(m_continue, &QPushButton::clicked, this, [this]() {
        if (m_chosen.isEmpty() || m_chosen == QLatin1String("__random__")) return;
        m_action = Action::Continue;
        emit actionChosen(m_action, m_chosen);
    });

    setHasPlayableSave(false);
    setCampaigns(campaigns, currentId);
}

void CampaignBrowserWidget::setCampaigns(const QJsonArray& campaigns, const QString& currentId) {
    if (!m_filled || campaigns != m_campaigns) {
        m_campaigns = campaigns;
        m_entries.clear();
        for (const QJsonValue& value : campaigns) {
            Entry entry;
            entry.data = value.toObject();
            entry.id = entry.data["id"].toString();
            entry.name = entry.data["name"].toString();
            entry.description = entry.data["description"].toString();
            for (const QJsonValue& chapter : entry.data["chapters"].toArray())
                entry.chapterNames << chapter.toString();
            entry.chapters = entry.chapterNames.size();
            entry.mapArea = entry.data["averageWidth"].toInt() * entry.data["averageHeight"].toInt();
            m_entries << entry;
        }
        Entry random;
        random.id = QStringLiteral("__random__");
        random.name = tr("Random campaign...");
        random.description = tr("Generate a new campaign with the map maker.");
        m_entries << random;
        m_filled = true;
    }
    m_chosen = currentId;
    rebuildList();
}

void CampaignBrowserWidget::setHasPlayableSave(bool on) {
    m_hasPlayableSave = on;
    selectionChanged();
}

void CampaignBrowserWidget::setCurrentCampaign(const QString& id) {
    if (m_chosen == id && m_table->currentRow() >= 0) return;
    m_chosen = id;
    rebuildList();
}

void CampaignBrowserWidget::rebuildList() {
    const QString needle = m_filter->text().trimmed().toLower();
    QList<int> rows;
    for (int i = 0; i < m_entries.size(); ++i) {
        const Entry& entry = m_entries[i];
        const QString haystack = entry.name + QLatin1Char('\n') + entry.description + QLatin1Char('\n')
                                 + entry.chapterNames.join(QLatin1Char('\n'));
        if (needle.isEmpty() || haystack.toLower().contains(needle)) rows << i;
    }
    const auto byName = [](const Entry& a, const Entry& b) {
        return QString::localeAwareCompare(a.name, b.name) < 0;
    };
    const int sort = m_sort->currentIndex();
    std::sort(rows.begin(), rows.end(), [&](int a, int b) {
        const Entry& left = m_entries[a];
        const Entry& right = m_entries[b];
        switch (sort) {
        case 1:
            if (left.chapters != right.chapters) return left.chapters > right.chapters;
            return byName(left, right);
        case 2:
        case 3: {
            const bool leftKnown = left.mapArea > 0;
            const bool rightKnown = right.mapArea > 0;
            if (leftKnown != rightKnown) return leftKnown;  // unknown sizes always last
            if (leftKnown && left.mapArea != right.mapArea)
                return sort == 2 ? left.mapArea > right.mapArea : left.mapArea < right.mapArea;
            return byName(left, right);
        }
        default:
            return byName(left, right);
        }
    });

    m_table->setRowCount(rows.size());
    for (int row = 0; row < rows.size(); ++row) {
        const Entry& entry = m_entries[rows[row]];
        const QString size = entry.mapArea > 0
                                 ? tr("%1x%2").arg(entry.data["averageWidth"].toInt()).arg(entry.data["averageHeight"].toInt())
                                 : tr("unknown");
        const int next = entry.data["next"].toInt();
        const QString progress = entry.id == QLatin1String("__random__") ? tr("Generate new")
                                 : campaignCompleted(next, entry.chapters) ? tr("Completed")
                                 : next > 0 ? tr("Chapter %1 of %2").arg(next + 1).arg(entry.chapters)
                                            : tr("Not started");
        const QStringList cells = {entry.name, entry.chapters > 0 ? QString::number(entry.chapters) : QStringLiteral("-"),
                                   size, progress};
        for (int column = 0; column < cells.size(); ++column) {
            auto* item = new QTableWidgetItem(cells[column]);
            item->setData(Qt::UserRole, entry.id);
            m_table->setItem(row, column, item);
        }
    }
    fitColumns();
    if (m_table->rowCount() > 0) {
        int selected = 0;
        for (int row = 0; row < m_table->rowCount(); ++row)
            if (m_table->item(row, 0)->data(Qt::UserRole).toString() == m_chosen) {
                selected = row;
                break;
            }
        m_table->selectRow(selected);
    } else {
        selectionChanged();
    }
}

void CampaignBrowserWidget::fitColumns() {
    m_table->resizeColumnsToContents();
    // QTableWidget adds a little padding already; this keeps names from touching the
    // next column without letting the first column claim half the window.
    constexpr int kTextMargin = 18;
    int width = m_table->verticalHeader()->width();
    for (int column = 0; column < m_table->columnCount(); ++column) {
        const int columnWidth = m_table->columnWidth(column) + kTextMargin;
        m_table->setColumnWidth(column, columnWidth);
        width += columnWidth;
    }
    width += 2 * m_table->frameWidth() + 2;
    m_table->setMaximumWidth(width);
}

void CampaignBrowserWidget::selectionChanged() {
    QTableWidgetItem* cell = m_table->item(m_table->currentRow(), 0);
    m_chosen = cell ? cell->data(Qt::UserRole).toString() : QString();
    m_start->setEnabled(!m_chosen.isEmpty());
    const Entry* selected = nullptr;
    for (const Entry& entry : m_entries)
        if (entry.id == m_chosen) {
            selected = &entry;
            break;
        }
    const bool canContinue = m_hasPlayableSave && selected && selected->id != QLatin1String("__random__")
                             && selected->data["next"].toInt() > 0
                             && !campaignCompleted(selected->data["next"].toInt(), selected->chapters);
    m_continue->setVisible(m_hasPlayableSave);
    m_continue->setEnabled(canContinue);
    if (m_chosen.isEmpty()) {
        m_details->clear();
        return;
    }
    if (!selected) return;
    if (selected->id == QLatin1String("__random__")) {
        m_details->setText(tr("<h3>%1</h3><p>%2</p>").arg(selected->name.toHtmlEscaped(), selected->description.toHtmlEscaped()));
        return;
    }
    const int next = selected->data["next"].toInt();
    const QString progress = campaignCompleted(next, selected->chapters)
                                 ? tr("Completed: all %1 chapters won. Start from beginning to play again.")
                                       .arg(selected->chapters)
                                 : next > 0
                                     ? tr("Saved progress starts at chapter %1 of %2. Start from beginning clears it.")
                                           .arg(next + 1)
                                           .arg(selected->chapters)
                                     : tr("No saved progress yet: this starts at chapter 1.");
    const QString size = selected->mapArea > 0
                             ? tr("%1x%2").arg(selected->data["averageWidth"].toInt()).arg(selected->data["averageHeight"].toInt())
                             : tr("unknown");
    const QString race = selected->data["playerRace"].toString();
    const QString raceLine = race.isEmpty() || race == QLatin1String("random")
                                 ? tr("From the first chapter")
                                 : race.toHtmlEscaped();
    const int carry = selected->data["carryHeroes"].toInt(1);
    const QString carryLine = carry > 0
                                  ? tr("Yes: your best hero (level) carries over with a fresh army of your race.")
                                  : tr("No carryover: each chapter starts fresh.");
    m_details->setText(tr("<h3>%1</h3><p>%2</p><p><b>Faction:</b> %3</p><p><b>Hero carryover:</b> %4</p><p><b>Chapters (%5):</b> %6</p><p><b>Average map:</b> %7</p><p>%8</p>")
                           .arg(selected->name.toHtmlEscaped(), selected->description.toHtmlEscaped(),
                                raceLine, carryLine)
                           .arg(selected->chapters)
                           .arg(selected->chapterNames.join(QStringLiteral(", ")).toHtmlEscaped(), size, progress));
}

}  // namespace kot::client
