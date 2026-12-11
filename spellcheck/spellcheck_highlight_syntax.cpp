// This file is part of Desktop App Toolkit,
// a set of libraries for developing nice desktop applications.
//
// For license and copyright information please follow this link:
// https://github.com/desktop-app/legal/blob/master/LEGAL
//
#include "spellcheck/spellcheck_highlight_syntax.h"

#include "base/base_file_utilities.h"
#include "base/debug_log.h"
#include "base/flat_map.h"
#include "base/flat_set.h"
#include "crl/crl_object_on_thread.h"

#include <QtCore/QFile>
#include <QtCore/QtEndian>

#include <xxhash.h>
#include <deque>
#include <string_view>

void spellchecker_InitHighlightingResource() {
#ifdef Q_OS_MACOS // Use resources from the .app bundle on macOS.

	base::RegisterBundledResources(u"lib_spellcheck.rcc"_q);

#else // Q_OS_MACOS

	Q_INIT_RESOURCE(highlighting);

#endif // Q_OS_MACOS
}

namespace Spellchecker {
namespace {

constexpr auto kCacheLimit = 256;
constexpr auto kTokenBytes = 20;

SyntaxTokenizer Tokenizer;
base::flat_map<XXH64_hash_t, EntitiesInText> Cache;
std::deque<XXH64_hash_t> CacheOrder;
base::flat_set<XXH64_hash_t> Pending;
HighlightProcessId ProcessIdAutoIncrement/* = 0*/;
rpl::event_stream<HighlightProcessId> ReadyStream;
bool ReadyFiring = false;

class QueuedHighlighter final {
public:
	explicit QueuedHighlighter(SyntaxTokenizer tokenizer);

	struct Request {
		uint64 hash = 0;
		QString text;
		QString language;
	};
	void process(Request request);
	void notify(HighlightProcessId id);

private:
	[[nodiscard]] std::optional<EntitiesInText> highlight(
		const Request &request);

	const SyntaxTokenizer _tokenizer;
	QByteArray _grammars;

};

crl::object_on_thread<QueuedHighlighter> *Worker = nullptr;

[[nodiscard]] crl::object_on_thread<QueuedHighlighter> &Highlighter() {
	if (!Worker) {
		Worker = new crl::object_on_thread<QueuedHighlighter>(
			SyntaxTokenizer(Tokenizer));
	}
	return *Worker;
}

[[nodiscard]] const QString &LookupAlias(const QString &language) {
	static const auto kAliases = base::flat_map<QString, QString>{
		{ u"patch"_q, u"diff"_q },
	};
	const auto i = kAliases.find(language);
	return (i != end(kAliases)) ? i->second : language;
}

// Like prism.js themes: by type, then by alias, else as the parent.
[[nodiscard]] int ColorOf(
		std::string_view type,
		std::string_view alias,
		int parent) {
	static const auto colors = base::flat_map<std::string_view, int>{
		{ "comment"      , 1 },
		{ "block-comment", 1 },
		{ "prolog"       , 1 },
		{ "doctype"      , 1 },
		{ "cdata"        , 1 },
		{ "punctuation"  , 2 },
		{ "property"     , 3 },
		{ "tag"          , 3 },
		{ "boolean"      , 3 },
		{ "number"       , 3 },
		{ "constant"     , 3 },
		{ "symbol"       , 3 },
		{ "deleted"      , 3 },
		{ "selector"     , 4 },
		{ "attr-name"    , 4 },
		{ "string"       , 4 },
		{ "char"         , 4 },
		{ "builtin"      , 4 },
		{ "operator"     , 5 },
		{ "entity"       , 5 },
		{ "url"          , 5 },
		{ "atrule"       , 6 },
		{ "attr-value"   , 6 },
		{ "keyword"      , 6 },
		{ "function"     , 6 },
		{ "class-name"   , 7 },
		{ "inserted"     , 8 },
	};
	const auto i = colors.find(type);
	if (i != end(colors)) {
		return i->second;
	}
	const auto j = colors.find(alias);
	return (j != end(colors)) ? j->second : parent;
}

[[nodiscard]] bool IsUtf8Continuation(uchar byte) {
	return (byte & 0xC0) == 0x80;
}

[[nodiscard]] std::optional<EntitiesInText> ParseAnswer(
		const QByteArray &body,
		const QByteArray &code,
		int length) {
	struct Scope {
		uint32 end = 0;
		uint64 byteEnd = 0;
		int color = 0;
	};
	auto data = body.constData();
	auto left = uint64(body.size());
	const auto number = [&](uint32 &value) {
		if (left < 4) {
			return false;
		}
		value = qFromLittleEndian<quint32>(data);
		data += 4;
		left -= 4;
		return true;
	};
	const auto string = [&](std::string_view &value) {
		auto size = uint32();
		if (!number(size) || size > left) {
			return false;
		}
		value = std::string_view(data, size);
		data += size;
		left -= size;
		return QByteArrayView(value.data(), qsizetype(size)).isValidUtf8();
	};
	const auto codeSize = uint64(code.size());
	const auto boundary = [&](uint64 position) {
		return (position == codeSize)
			|| !IsUtf8Continuation(uchar(code[qsizetype(position)]));
	};
	auto count = uint32();
	if (!number(count) || count > left / kTokenBytes) {
		return std::nullopt;
	}
	auto stack = std::vector<Scope>{ { count, codeSize, 0 } };
	auto entities = EntitiesInText();
	auto position = uint64();
	auto offset = 0;
	auto empty = uint64();
	for (auto i = uint32(); ; ++i) {
		while (!stack.empty() && stack.back().end == i) {
			if (stack.back().byteEnd != position) {
				return std::nullopt;
			}
			stack.pop_back();
		}
		if (i == count) {
			break;
		}
		auto start = uint32();
		auto size = uint32();
		auto end = uint32();
		auto type = std::string_view();
		auto alias = std::string_view();
		const auto &parent = stack.back();
		if (!number(start)
			|| !number(size)
			|| !number(end)
			|| !string(type)
			|| !string(alias)
			|| start != position
			|| size > parent.byteEnd - position
			|| !boundary(position + size)
			|| end <= i
			|| end > parent.end) {
			return std::nullopt;
		} else if (!type.empty() || !alias.empty()) {
			if (size && end == i + 1) {
				return std::nullopt;
			}
			const auto color = ColorOf(type, alias, parent.color);
			stack.push_back({ end, position + size, color });
			continue;
		} else if (end != i + 1) {
			return std::nullopt;
		}
		auto utf16 = 0;
		for (const auto till = position + size; position != till; ++position) {
			const auto byte = uchar(code[qsizetype(position)]);
			if (!IsUtf8Continuation(byte)) {
				utf16 += (byte >= 0xF0) ? 2 : 1;
			}
		}
		if (parent.color) {
			if (!size && ++empty > codeSize + 1) {
				return std::nullopt;
			}
			entities.push_back(EntityInText(
				EntityType::Colorized,
				offset,
				utf16,
				QChar(ushort(parent.color))));
		}
		offset += utf16;
	}
	if (left || offset != length) {
		return std::nullopt;
	}
	return entities;
}

QueuedHighlighter::QueuedHighlighter(SyntaxTokenizer tokenizer)
: _tokenizer(std::move(tokenizer)) {
	spellchecker_InitHighlightingResource();
}

void QueuedHighlighter::process(Request request) {
	auto entities = highlight(request);
	const auto hash = request.hash;
	crl::on_main([hash, entities = std::move(entities)]() mutable {
		Pending.remove(hash);
		if (!entities || !Cache.emplace(hash, std::move(*entities)).second) {
			return;
		}
		CacheOrder.push_back(hash);
		while (CacheOrder.size() > kCacheLimit) {
			Cache.remove(CacheOrder.front());
			CacheOrder.pop_front();
		}
	});
}

std::optional<EntitiesInText> QueuedHighlighter::highlight(
		const Request &request) {
	if (_grammars.isEmpty()) {
		auto file = QFile(u":/misc/grammars.dat"_q);
		if (file.open(QIODevice::ReadOnly)) {
			_grammars = file.readAll();
		}
		if (_grammars.isEmpty()) {
			LOG(("Highlighting Error: Could not read the grammars."));
			return std::nullopt;
		}
	}
	const auto code = request.text.toUtf8();
	const auto answer = _tokenizer(
		_grammars,
		LookupAlias(request.language.toLower()).toUtf8(),
		code);
	if (!answer) {
		return std::nullopt;
	}
	auto result = ParseAnswer(*answer, code, int(request.text.size()));
	if (!result) {
		LOG(("Highlighting Error: Wrong answer for %1 bytes of code."
			).arg(code.size()));
	}
	return result;
}

void QueuedHighlighter::notify(HighlightProcessId id) {
	crl::on_main([=] {
		const auto firing = std::exchange(ReadyFiring, true);
		ReadyStream.fire_copy(id);
		ReadyFiring = firing;
	});
}

struct CacheResult {
	uint64 hash = 0;
	const EntitiesInText *list = nullptr;

	explicit operator bool() const {
		return list != nullptr;
	}
};
[[nodiscard]] CacheResult FindInCache(
		const TextWithEntities &text,
		EntitiesInText::const_iterator i) {
	const auto view = QStringView(text.text).mid(i->offset(), i->length());
	const auto language = i->data();

	struct Destroyer {
		void operator()(XXH64_state_t *state) {
			if (state) {
				XXH64_freeState(state);
			}
		}
	};
	static const auto S = std::unique_ptr<XXH64_state_t, Destroyer>(
		XXH64_createState());

	const auto state = S.get();
	XXH64_reset(state, 0);
	XXH64_update(state, view.data(), view.size() * sizeof(ushort));
	XXH64_update(state, language.data(), language.size() * sizeof(ushort));
	const auto hash = XXH64_digest(state);

	const auto j = Cache.find(hash);
	return { hash, (j != Cache.cend()) ? &j->second : nullptr };
}

EntitiesInText::iterator Insert(
		TextWithEntities &text,
		EntitiesInText::iterator i,
		const EntitiesInText &entities) {
	auto next = i + 1;
	if (entities.empty()) {
		return next;
	}
	const auto offset = i->offset();
	if (next != text.entities.cend()
		&& next->type() == entities.front().type()
		&& next->offset() == offset + entities.front().offset()) {
		return next;
	}
	const auto length = i->length();
	for (const auto &entity : entities) {
		if (entity.offset() + entity.length() > length) {
			break;
		}
		auto j = text.entities.insert(next, entity);
		j->shiftRight(offset);
		next = j + 1;
	}
	return next;
}

void Schedule(
		uint64 hash,
		const TextWithEntities &text,
		EntitiesInText::const_iterator i) {
	Highlighter().with([
		hash,
		text = text.text.mid(i->offset(), i->length()),
		language = i->data()
	](QueuedHighlighter &instance) mutable {
		instance.process({ hash, std::move(text), std::move(language) });
	});
}

void Notify(uint64 processId) {
	Highlighter().with([processId](QueuedHighlighter &instance) {
		instance.notify(processId);
	});
}

} // namespace

void SetSyntaxTokenizer(SyntaxTokenizer tokenizer) {
	Tokenizer = std::move(tokenizer);
}

bool StopSyntaxHighlighting(Fn<void()> finishOnTokenizerThread) {
	Tokenizer = nullptr;
	if (!Worker) {
		return false;
	}
	Worker->with([=](QueuedHighlighter &) {
		finishOnTokenizerThread();
	});
	return true;
}

HighlightProcessId TryHighlightSyntax(TextWithEntities &text) {
	if (!Tokenizer) {
		return 0;
	}
	auto b = text.entities.begin();
	auto i = b;
	auto e = text.entities.end();
	const auto checking = [](const EntityInText &entity) {
		return (entity.type() == EntityType::Pre)
			&& !entity.data().isEmpty();
	};
	auto processId = HighlightProcessId();
	while (true) {
		i = std::find_if(i, e, checking);
		if (i == e) {
			break;
		} else if (const auto already = FindInCache(text, i)) {
			i = Insert(text, i, *already.list);
			b = text.entities.begin();
			e = text.entities.end();
		} else {
			// A Ready's rebuild leaves a settled miss for its next use.
			if (!ReadyFiring || Pending.contains(already.hash)) {
				// Skip re-scheduling an already-queued block.
				if (Pending.emplace(already.hash).second) {
					Schedule(already.hash, text, i);
				}
				if (!processId) {
					processId = ++ProcessIdAutoIncrement;
				}
			}
			++i;
		}
	}
	if (processId) {
		Notify(processId);
	}
	return processId;
}

rpl::producer<HighlightProcessId> HighlightReady() {
	return ReadyStream.events();
}

} // namespace Spellchecker
