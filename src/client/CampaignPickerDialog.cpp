#include "client/CampaignPickerDialog.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QListWidgetItem>
#include <QPushButton>
#include <QVBoxLayout>
#include <algorithm>

#include "client/Settings.h"

namespace kot::client {

CampaignPickerDialog::CampaignPickerDialog(const QJsonArray& campaigns, const QString& currentId, QWidget* parent)
    : QDialog(parent), m_chosen(currentId) {
    setObjectName(QStringLiteral("campaignPickerDialog"));
    rememberGeometry(this, QStringLiteral("campaignPickerDialog"));
    setWindowTitle(tr("Choose a campaign"));
    resize(900, 560);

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

    m_list = new QListWidget(this);
    m_list->setObjectName(QStringLiteral("campaignList"));
    m_list->setAlternatingRowColors(true);
    m_details = new QLabel(this);
    m_details->setObjectName(QStringLiteral("campaignDetails"));
    m_details->setWordWrap(true);
    m_details->setMinimumHeight(90);

    auto* buttons = new QHBoxLayout();
    m_back = new QPushButton(tr("Back"), this);
    m_back->setObjectName(QStringLiteral("campaignBackButton"));
    m_continue = new QPushButton(tr("Continue from last saved"), this);
    m_continue->setObjectName(QStringLiteral("campaignContinueButton"));
    m_start = new QPushButton(tr("Start from beginning"), this);
    m_start->setObjectName(QStringLiteral("campaignStartButton"));
    m_start->setDefault(true);
    for (QPushButton* button : {m_back, m_continue, m_start}) {
        button->setMinimumHeight(36);
        buttons->addWidget(button);
    }
    buttons->addStretch(1);

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(top);
    layout->addWidget(m_list, 1);
    layout->addWidget(m_details);
    layout->addLayout(buttons);

    connect(m_filter, &QLineEdit::textChanged, this, &CampaignPickerDialog::rebuildList);
    connect(m_sort, &QComboBox::currentIndexChanged, this, &CampaignPickerDialog::rebuildList);
    connect(m_list, &QListWidget::currentItemChanged, this, &CampaignPickerDialog::selectionChanged);
    connect(m_list, &QListWidget::itemDoubleClicked, this, [this]() { m_start->click(); });
    connect(m_back, &QPushButton::clicked, this, &QDialog::reject);
    connect(m_start, &QPushButton::clicked, this, [this]() {
        if (m_chosen.isEmpty()) return;
        m_action = Action::StartBeginning;
        accept();
    });
    connect(m_continue, &QPushButton::clicked, this, [this]() {
        if (m_chosen.isEmpty()) return;
        m_action = Action::LoadSave;
        accept();
    });

    rebuildList();
}

void CampaignPickerDialog::rebuildList() {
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

    m_list->clear();
    for (int i : rows) {
        const Entry& entry = m_entries[i];
        const QString size = entry.mapArea > 0
                                 ? tr("avg map %1x%2").arg(entry.data["averageWidth"].toInt()).arg(entry.data["averageHeight"].toInt())
                                 : tr("map size unknown");
        auto* item = new QListWidgetItem(tr("%1\n%2 chapters | %3\n%4")
                                             .arg(entry.name)
                                             .arg(entry.chapters)
                                             .arg(size, entry.description));
        item->setData(Qt::UserRole, entry.id);
        item->setToolTip(entry.description);
        m_list->addItem(item);
    }
    if (m_list->count() > 0) {
        int selected = 0;
        for (int row = 0; row < m_list->count(); ++row)
            if (m_list->item(row)->data(Qt::UserRole).toString() == m_chosen) {
                selected = row;
                break;
            }
        m_list->setCurrentRow(selected);
    } else {
        selectionChanged();
    }
}

void CampaignPickerDialog::selectionChanged() {
    QListWidgetItem* item = m_list->currentItem();
    m_chosen = item ? item->data(Qt::UserRole).toString() : QString();
    m_start->setEnabled(!m_chosen.isEmpty());
    m_continue->setEnabled(!m_chosen.isEmpty() && m_chosen != QLatin1String("__random__"));
    if (m_chosen.isEmpty()) {
        m_details->clear();
        return;
    }
    const Entry* selected = nullptr;
    for (const Entry& entry : m_entries)
        if (entry.id == m_chosen) {
            selected = &entry;
            break;
        }
    if (!selected) return;
    if (selected->id == QLatin1String("__random__")) {
        m_details->setText(tr("<b>%1</b><br>%2").arg(selected->name.toHtmlEscaped(), selected->description.toHtmlEscaped()));
        return;
    }
    const int next = selected->data["next"].toInt();
    const QString progress = next > 0
                                 ? tr("Saved progress starts at chapter %1 of %2. Start from beginning clears it.")
                                       .arg(next + 1)
                                       .arg(selected->chapters)
                                 : tr("No saved progress yet: this starts at chapter 1.");
    const QString size = selected->mapArea > 0
                             ? tr("%1x%2").arg(selected->data["averageWidth"].toInt()).arg(selected->data["averageHeight"].toInt())
                             : tr("unknown");
    m_details->setText(tr("<b>%1</b><br>%2<br><br>Chapters: %3 | Average map: %4<br>Chapter names: %5<br>%6")
                           .arg(selected->name.toHtmlEscaped(), selected->description.toHtmlEscaped())
                           .arg(selected->chapters)
                           .arg(size, selected->chapterNames.join(QStringLiteral(", ")).toHtmlEscaped(), progress));
}

}  // namespace kot::client
