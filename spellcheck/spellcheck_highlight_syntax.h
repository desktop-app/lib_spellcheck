// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#pragma once

#include "ui/text/text_entity.h"

#include <optional>

namespace Spellchecker {

using HighlightProcessId = uint64;
using SyntaxTokenizer = Fn<std::optional<QByteArray>(
	const QByteArray &grammars,
	const QByteArray &language,
	const QByteArray &code)>;

void SetSyntaxTokenizer(SyntaxTokenizer tokenizer);
[[nodiscard]] bool StopSyntaxHighlighting(Fn<void()> finishOnTokenizerThread);

// Returning zero means we highlighted everything already.
[[nodiscard]] HighlightProcessId TryHighlightSyntax(TextWithEntities &text);
[[nodiscard]] rpl::producer<HighlightProcessId> HighlightReady();

} // namespace Spellchecker
