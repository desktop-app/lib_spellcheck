// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#pragma once

#include <QtWidgets/QWidget> // input_fields.h

#include "spellcheck/document_spelling.h"
#include "ui/widgets/fields/input_field.h"

#include <QtGui/QSyntaxHighlighter>
#include <QtGui/QTextBlock>
#include <QtWidgets/QTextEdit>

#include <rpl/event_stream.h>

namespace Spellchecker {

class SpellingHighlighter final : public QSyntaxHighlighter {

public:
	using CustomContextMenuItem = DocumentSpelling::CustomContextMenuItem;

	SpellingHighlighter(
		not_null<Ui::InputField*> field,
		rpl::producer<bool> enabled,
		std::optional<CustomContextMenuItem> customContextMenuItem
			= std::nullopt);

protected:
	void highlightBlock(const QString &text) override;
	bool eventFilter(QObject *o, QEvent *e) override;

private:
#ifdef QT_SPELLCHECK_UNDERLINE_FROM_CHROME
	void updatePalette();
#endif // QT_SPELLCHECK_UNDERLINE_FROM_CHROME
	void showSpellcheckerMenu();

	std::vector<QTextBlock> blocksFromRange(int pos, int length);

	QTextCharFormat _misspelledFormat;

	not_null<Ui::InputField*> _field;
	not_null<QTextEdit*> _textEdit;
	DocumentSpelling _spelling;

	rpl::lifetime _lifetime;

};

} // namespace Spellchecker
