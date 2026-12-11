// Versioned raw-manifest / native-frames / content report I/O (T08).
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "engine/ContentIdentity.h"

namespace shiftloom::ma {

// Minimal strict JSON value (objects keep insertion order).
class Json {
public:
  enum class Type { Null, Bool, Int, Double, String, Array, Object };

  Json() = default;
  static Json boolean(bool v);
  static Json integer(std::int64_t v);
  static Json number(double v);
  static Json string(std::string v);
  static Json array();
  static Json object();

  Type type() const { return type_; }
  bool isNumber() const { return type_ == Type::Int || type_ == Type::Double; }
  bool asBool() const;
  std::int64_t asInt() const;   // only Type::Int
  double asNumber() const;      // Int or Double
  const std::string& asString() const;
  const std::vector<Json>& items() const;
  void push(Json v);
  Json& set(const std::string& key, Json v);
  const Json* find(const std::string& key) const;
  const Json& at(const std::string& key) const;  // throws if missing
  std::size_t size() const;

  std::string dump(int indent = 2) const;
  static Json parse(const std::string& text);

private:
  void write(std::string& out, int indent, int level) const;
  Type type_ = Type::Null;
  bool b_ = false;
  std::int64_t i_ = 0;
  double d_ = 0.0;
  std::string s_;
  std::vector<Json> items_;
  std::vector<std::string> keys_;
};

Json metaToJson(const FrameMeta& meta);
FrameMeta metaFromJson(const Json& json);  // strict; validates

// One native-frames.json entry; `raw` is a safe relative path (generic '/').
struct DescriptorEntry {
  FrameMeta meta;
  std::string raw;
};

std::string writeNativeDescriptor(const std::vector<DescriptorEntry>& entries);
std::vector<DescriptorEntry> parseNativeDescriptor(const std::string& text);

// Checks ordering/missing/duplicate rules; throws on violation.
void validateDescriptorLayout(const std::vector<DescriptorEntry>& entries);

// Rejects absolute, drive, backslash, "." / ".." / empty segments.
std::string requireSafeRelativePath(const std::string& utf8);
// base / rel, refusing results that resolve (incl. symlinks) outside base.
std::filesystem::path resolveInside(const std::filesystem::path& base, const std::string& rel);

struct FrameDigest {
  FrameMeta meta;
  Digest digest;
};
struct ContentReport {
  std::vector<FrameDigest> frames;
  Digest target;
  Digest source;
};

// Reopens each frame through NativeFrameReader (bounded absolute-region row
// reads) and feeds ContentIdentity. Shared by identity-native and import
// verification.
ContentReport digestDescriptor(const std::vector<DescriptorEntry>& entries, const std::filesystem::path& baseDir);
// Combine already-known per-frame digests (importer acquisition stream).
ContentReport makeReport(const std::vector<DescriptorEntry>& entries, const std::vector<Digest>& digests);
std::string contentReportToJson(const ContentReport& report);

// Text file helpers.
std::string readTextFile(const std::filesystem::path& file);
void writeTextFile(const std::filesystem::path& file, const std::string& text);  // throws on failure
// Writes via a sibling temp file then renames over `file`.
void writeTextFileAtomic(const std::filesystem::path& file, const std::string& text);

// Exclusive import lock: created with O_CREAT|O_EXCL (CreateFileW CREATE_NEW),
// held for the whole acquisition+publication lifetime and removed by its owner
// on exit. An existing lock is NEVER broken automatically: the constructor
// throws an actionable error instead.
class ImportLock {
public:
  explicit ImportLock(const std::filesystem::path& file);
  ~ImportLock();
  ImportLock(const ImportLock&) = delete;
  ImportLock& operator=(const ImportLock&) = delete;

private:
  std::filesystem::path path_;
  std::intptr_t handle_ = -1;
};

// Fixed-name compatibility entry points (native-frames.json, content.json).
struct JsonPublish {
  std::filesystem::path temp;
  std::filesystem::path final;
};
// The single commit point is one atomic replacement of the canonical manifest
// (manifestTemp -> manifestFinal); the manifest references only immutable,
// generation-owned data. Failure before/at that rename leaves the previous
// manifest untouched. The compat entry points are replaced afterwards, each by
// an atomic rename; a failure there is reported (state: committed) and never
// rolled back. No pre-existing file or directory is moved or deleted.
void publishImport(const std::filesystem::path& manifestTemp, const std::filesystem::path& manifestFinal,
                   const std::vector<JsonPublish>& compat);

// Ownership-proven previous generation of the manifest currently published at
// `manifestPath` (read under the import lock, before the new import starts).
struct PreviousGeneration {
  std::filesystem::path dir;  // <manifestDir>/<base>/<gen-token>
  std::string token;          // literal gen-<16 lowercase hex>
};
// Returns a value only when the existing manifest is a parseable
// shiftloom.motion_alignment.raw_manifest (version 1 with F5 generation, or 2)
// whose descriptor/content paths are exactly <base>/<token>/native-frames.json
// and content.json, every path component below `manifestDir` is a real
// directory (no symlink/reparse point), and the generation's two immutable
// documents exist and match the manifest's recorded SHA-256. Anything else
// (absent, legacy, unparseable, moved, unprovable) yields nullopt: keep data.
std::optional<PreviousGeneration> findOwnedPreviousGeneration(const std::filesystem::path& manifestPath,
                                                              const std::filesystem::path& manifestDir);
// Removes the proven generation after a fully committed import. Returns an
// empty string on success, otherwise a message naming what was left behind.
// Never removes `current` (the new generation) or anything that contains or lies inside a path in
// `protectedPaths` (the original input files).
std::string retirePreviousGeneration(const PreviousGeneration& prev, const std::filesystem::path& current,
                                     const std::vector<std::filesystem::path>& protectedPaths);

std::string uniqueToken();

}  // namespace shiftloom::ma
