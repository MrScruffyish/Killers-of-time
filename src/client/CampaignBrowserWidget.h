#pragma once

#include <QJsonArray>
#include <QList>
#include <QString>
#include <QStringList>
#include <QWidget>

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;

namespace kot::client {

// The campaign page inside game setup: a searchable table with the long description
// in its own panel, plus the two ways to go on from the chosen campaign.
class CampaignBrowserWidget : public QWidget {
    Q_OBJECT
public:
    enum class Action { None, StartBeginning, LoadSave };

    explicit CampaignBrowserWidget(const QJsonArray& campaigns = {}, const QString& currentId = {},
                                   QWidget* parent = nullptr);

    // Only saves this build can load count: the list can contain old/incompatible ones.
    static bool hasPlayableSave(const QJsonArray& games);

    QString chosenCampaign() const { return m_chosen; }
    Action action() const { return m_action; }
    // The campaign list arrives with the server's content, after the page is built.
    void setCampaigns(const QJsonArray& campaigns, const QString& currentId);
    void setHasPlayableSave(bool on);
    void setCurrentCampaign(const QString& id);

signals:
    void actionChosen(kot::client::CampaignBrowserWidget::Action action, const QString& campaignId);

private slots:
    void rebuildList();
    void selectionChanged();

private:
    void fitColumns();
    struct Entry {
        QJsonObject data;
        QString id;
        QString name;
        QString description;
        QStringList chapterNames;
        int chapters = 0;
        int mapArea = 0;
    };

    QList<Entry> m_entries;
    QJsonArray m_campaigns;
    QLineEdit* m_filter;
    QComboBox* m_sort;
    QTableWidget* m_table;
    QLabel* m_details;
    QPushButton* m_start;
    QPushButton* m_continue;
    QString m_chosen;
    Action m_action = Action::None;
    bool m_hasPlayableSave = false;
    bool m_filled = false;
};

}  // namespace kot::client
