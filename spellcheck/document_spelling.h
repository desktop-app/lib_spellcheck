// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//

#pragma once

#include "base/timer.h"
#include "base/unique_qptr.h"
#include "base/weak_ptr.h"
#include "spellcheck/spellcheck_types.h"
#include "ui/text/text_entity.h"

#include <QtGui/QTextBlock>
#include <QtGui/QTextCursor>
#include <QtGui/QTextDocument>

#include <rpl/event_stream.h>
#include <rpl/lifetime.h>

class QKeyEvent;
class QMenu;
class QWidget;

namespace style {
struct PopupMenu;
} // namespace style

namespace Ui {
class PopupMenu;
} // namespace Ui

namespace Spellchecker {

// Finds misspelled words in a document that is edited by somebody else and
// writes nothing into it. Lives on the main thread, checks on others. Tags of
// the text are read from its formats, where Ui::InputField has them.
class DocumentSpelling final : public base::has_weak_ptr {
public:
	struct CustomContextMenuItem {
		QString title;
		Fn<void()> callback;
	};
	struct Args {
		not_null<QTextDocument*> document;
		Fn<QTextCursor()> cursor;

		// Puts the text in place of what is selected, in one undo step.
		Fn<void(const QTextCursor &word, const QString &text)> replace;

		rpl::producer<bool> enabled;
		std::optional<CustomContextMenuItem> customContextMenuItem;
	};

	explicit DocumentSpelling(Args &&args);
	~DocumentSpelling();

	// Marks of the changed blocks have to be asked for anew after it.
	void contentsChange(int pos, int removed, int added);
	void tagApplied(const QString &tag, int position, int length);

	// Of the widget that has the keyboard, before it takes them.
	void process(not_null<QEvent*> e);

	void checkCurrentText();
	[[nodiscard]] bool enabled() const;
	[[nodiscard]] bool empty() const;

	// Counted from the start of the block.
	[[nodiscard]] MisspelledWords marks(const QTextBlock &block) const;

	// The part of the text where marks have changed, nothing for all of it.
	[[nodiscard]] auto changes() const
		-> rpl::producer<std::optional<MisspelledWord>>;

	[[nodiscard]] static bool IsMenuShortcut(not_null<QKeyEvent*> e);

	// Windows system spellchecker forces us to perform spell operations
	// In another thread, so the word check and getting a list of suggestions
	// Are run asynchronously.
	// And then the context menu is filled in the main thread.
	void addMenuActions(
		not_null<QMenu*> parentMenu,
		QTextCursor cursorForPosition,
		Fn<void()> showMenuCallback,
		QPoint mousePosition);
	void showMenu(
		not_null<QWidget*> parent,
		QPoint globalPosition,
		const style::PopupMenu &st);

private:
	void setEnabled(bool enabled);
	void checkPending();
	void fillMenu(
		not_null<QMenu*> menu,
		QTextCursor cursorForPosition,
		FnMut<void(int firstSuggestionIndex)> show);
	void invokeCheckText(
		int textPosition,
		int textLength,
		Fn<void(MisspelledWords &&ranges)> callback);

	void checkChangedText();
	void checkSingleWord(const MisspelledWord &singleWord);
	MisspelledWords filterSkippableWords(MisspelledWords &ranges);
	bool isSkippableWord(const MisspelledWord &range);
	bool isSkippableWord(int position, int length);

	bool hasUnspellcheckableTag(int begin, int length);
	MisspelledWord getWordUnderPosition(int position);

	QString documentText();
	void updateDocumentText();
	QString partDocumentText(int pos, int length);
	int compareDocumentText(const QString &text, int textPos, int textLen);

	int size();
	QTextBlock findBlock(int pos);

	const not_null<QTextDocument*> _document;
	const Fn<QTextCursor()> _cursor;
	const Fn<void(const QTextCursor &word, const QString &text)> _replace;
	const std::optional<CustomContextMenuItem> _customContextMenuItem;

	QString _lastPlainText;
	int _countOfCheckingTextAsync = 0;

	MisspelledWords _cachedRanges;

	int _addedSymbols = 0;
	int _removedSymbols = 0;
	int _lastPosition = 0;
	bool _enabled = true;

	bool _isLastKeyRepeat = false;

	base::Timer _coldSpellcheckingTimer;
	base::unique_qptr<Ui::PopupMenu> _menu;

	rpl::event_stream<std::optional<MisspelledWord>> _changes;

	rpl::lifetime _lifetime;

};

// The place under the letters of each mark, for each line it is in, in the
// coordinates of the layout of the document: from the baseline of the line
// to its bottom.
[[nodiscard]] std::vector<QRectF> MarkRects(
	const QTextBlock &block,
	const MisspelledWords &marks);

} // namespace Spellchecker
