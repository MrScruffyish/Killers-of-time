#pragma once

class QDialog;

namespace kot::client {

// Lets a dialog that only offers "OK" (or "Close") be accepted with Escape,
// Enter or Space as well as by clicking. Callers with a real choice must not
// use it: all three keys would otherwise pick that dialog's default answer.
void makeSingleAnswerDismissable(QDialog* dialog);

}  // namespace kot::client
