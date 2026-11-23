#pragma once

#include <QDialog>
#include <QJsonArray>
#include <QList>
#include <QStringList>

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPushButton;

namespace kot::client {

// The full campaign browser in solo setup: every campaign, with search, sorting and
// two ways to go on from the chosen one.
class CampaignPickerDialog : public QDialog {
    Q_OBJECT
public:
    enum class Action { None, StartBeginning, LoadSave };

    CampaignPickerDialog(const QJsonArray& campaigns, const QString& currentId, QWidget* parent = nullptr);

    QString chosenCampaign() const { return m_chosen; }
    Action action() const { return m_action; }

private slots:
    void rebuildList();
    void selectionChanged();

private:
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
    QLineEdit* m_filter;
    QComboBox* m_sort;
    QListWidget* m_list;
    QLabel* m_details;
    QPushButton* m_back;
    QPushButton* m_start;
    QPushButton* m_continue;
    QString m_chosen;
    Action m_action = Action::None;
};

}  // namespace kot::client
