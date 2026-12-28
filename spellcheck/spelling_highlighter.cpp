// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//

#include "spellcheck/spelling_highlighter.h"

#include "styles/style_widgets.h"
#include "styles/palette.h"

namespace Spellchecker {

SpellingHighlighter::SpellingHighlighter(
	not_null<Ui::InputField*> field,
	rpl::producer<bool> enabled,
	std::optional<CustomContextMenuItem> customContextMenuItem)
: QSyntaxHighlighter(field->rawTextEdit()->document())
, _field(field)
, _textEdit(field->rawTextEdit())
, _spelling({
	.document = document(),
	.cursor = [=] { return field->rawTextEdit()->textCursor(); },
	.replace = [=](const QTextCursor &word, const QString &text) {
		const auto raw = field->rawTextEdit();
		const auto oldTextCursor = raw->textCursor();
		raw->setTextCursor(word);
		raw->textCursor().insertText(text);
		raw->setTextCursor(oldTextCursor);
	},
	.enabled = rpl::duplicate(enabled),
	.customContextMenuItem = std::move(customContextMenuItem),
}) {
#ifdef QT_SPELLCHECK_UNDERLINE_FROM_CHROME
	_misspelledFormat.setUnderlineStyle(QTextCharFormat::SpellCheckUnderline);
	style::PaletteChanged(
	) | rpl::on_next([=] {
		updatePalette();
		rehighlight();
	}, _lifetime);
	updatePalette();
#else // QT_SPELLCHECK_UNDERLINE_FROM_CHROME
	// Marked for the field to draw the mark itself: what vanilla Qt draws
	// for SpellCheckUnderline is a plain wave, not the mark of Chrome.
	_misspelledFormat.setProperty(Ui::InputField::kMisspelledProperty, true);
	style::PaletteChanged(
	) | rpl::on_next([=] {
		rehighlight();
	}, _lifetime);
#endif // QT_SPELLCHECK_UNDERLINE_FROM_CHROME

	_field->documentContentsChanges(
	) | rpl::on_next([=](const auto &value) {
		const auto &[pos, removed, added] = value;
		_spelling.contentsChange(pos, removed, added);
	}, _lifetime);

	_field->markdownTagApplies(
	) | rpl::on_next([=](auto markdownTag) {
		_spelling.tagApplied(
			markdownTag.tag,
			markdownTag.internalStart,
			markdownTag.internalLength);
	}, _lifetime);

	_spelling.changes(
	) | rpl::on_next([=](std::optional<MisspelledWord> part) {
		if (!part) {
			rehighlight();
			return;
		}
		for (const auto &b : blocksFromRange(part->first, part->second)) {
			rehighlightBlock(b);
		}
	}, _lifetime);

	std::move(
		enabled
	) | rpl::on_next([=](bool value) {
		if (value) {
			_field->installEventFilter(this);
			_textEdit->installEventFilter(this);
			_textEdit->viewport()->installEventFilter(this);
		} else {
			_field->installEventFilter(this);
			_textEdit->removeEventFilter(this);
			_textEdit->viewport()->removeEventFilter(this);
		}
	}, _lifetime);

	_field->addContextMenuHook([=](
			Ui::InputField::ContextMenuRequest request) {
		if (!_spelling.enabled()) {
			return;
		}
		// Spell operations may run in another thread (Windows system
		// spellchecker), so we defer showing the menu until they finish.
		_spelling.addMenuActions(
			request.menu,
			_textEdit->cursorForPosition(request.event->pos()),
			request.awaitAsyncWork(),
			request.event->globalPos());
	});
}

#ifdef QT_SPELLCHECK_UNDERLINE_FROM_CHROME
void SpellingHighlighter::updatePalette() {
	_misspelledFormat.setUnderlineColor(st::spellUnderline->c);
}
#endif // QT_SPELLCHECK_UNDERLINE_FROM_CHROME

void SpellingHighlighter::highlightBlock(const QString &text) {
	if (_spelling.empty() || text.isEmpty()) {
		return;
	}
	for (const auto &[from, length] : _spelling.marks(currentBlock())) {
		setFormat(from, length, _misspelledFormat);
	}
	setCurrentBlockState(0);
}

bool SpellingHighlighter::eventFilter(QObject *o, QEvent *e) {
	if (!_spelling.enabled()) {
		return false;
	} else if (o == _field) {
		if (e->type() == QEvent::KeyPress) {
			const auto k = static_cast<QKeyEvent*>(e);
			if (DocumentSpelling::IsMenuShortcut(k)) {
				showSpellcheckerMenu();
				return true;
			}
		}
		return false;
	}
	const auto pressed = (e->type() == QEvent::MouseButtonPress);
	if (pressed == (o == _textEdit->viewport())) {
		_spelling.process(e);
	}
	return false;
}

void SpellingHighlighter::showSpellcheckerMenu() {
	const auto rect = _textEdit->cursorRect(_textEdit->textCursor());
	_spelling.showMenu(
		_textEdit,
		_textEdit->viewport()->mapToGlobal(rect.topLeft()),
		_field->st().menu);
}

std::vector<QTextBlock> SpellingHighlighter::blocksFromRange(
		int pos,
		int length) {
	auto b = document()->findBlock(pos);
	auto blocks = std::vector<QTextBlock>{b};
	const auto end = pos + length;
	while (!b.contains(end) && (b != document()->end())) {
		if ((b = b.next()).isValid()) {
			blocks.push_back(b);
		}
	}
	return blocks;
}

} // namespace Spellchecker
