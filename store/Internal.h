// Store internals. T12.
#pragma once

#include <filesystem>

#include "store/ResultStore.h"

namespace shiftloom::store::detail {

// Canonical encodings used for equality (SERIALIZATION.md).
std::string canonicalSettings(const Settings& settings);
std::string canonicalEdits(const Edits& edits);

bool validPayloadName(const std::string& name);
bool validUuid(const std::string& value);

// Product-specific structural rules for one output record (F-4/M-3 evidence floor), shared by
// publication (checkSnapshot) and restore (parseManifest) so incomplete evidence can never succeed.
// nullptr = structurally complete; otherwise the reason. See SERIALIZATION.md.
const char* outputStructureError(Kind kind, bool maskConnected, const OutputRecord& o);

inline std::filesystem::path fromUtf8(const std::string& s) { return std::filesystem::u8path(s); }

std::string newUuid();
// Creates missing components and makes each new directory entry durable.
void createDirectoriesDurable(const std::filesystem::path& dir);
// Creates a new file (never overwrites), writes and flushes it.
void writeFileDurable(const std::filesystem::path& file, const void* data, std::size_t size);
// Atomic rename plus durability of the directory entry. renamed=true once the destination exists.
void renameDurable(const std::filesystem::path& from, const std::filesystem::path& to, bool& renamed);
void flushDirectory(const std::filesystem::path& dir);

}  // namespace shiftloom::store::detail
