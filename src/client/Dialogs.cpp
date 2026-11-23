#include "client/Dialogs.h"

#include <QDialog>
#include <QKeySequence>
#include <QShortcut>
#include <QVector>

namespace kot::client {

void makeSingleAnswerDismissable(QDialog* dialog) {
    if (!dialog) return;
    // Return and Enter are separate keys (main keyboard and keypad).
    for (const Qt::Key key : {Qt::Key_Escape, Qt::Key_Return, Qt::Key_Enter, Qt::Key_Space}) {
        auto* shortcut = new QShortcut(QKeySequence(key), dialog);
        shortcut->setContext(Qt::WidgetWithChildrenShortcut);
        QObject::connect(shortcut, &QShortcut::activated, dialog, [dialog]() {
            // A key can also reach the dialog's own default button; accept once.
            if (dialog->isVisible()) dialog->accept();
        });
    }
}

}  // namespace kot::client
