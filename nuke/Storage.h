#pragma once

#include "nuke/MotionAlignNuke.h"
#include <DDImage/Knobs.h>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace shiftloom::ma::nuke {

inline void openPanelButton(DD::Image::Knob_Callback f) {
  using namespace DD::Image;
  PyScript_knob(f, "from shiftloom_native import native\nnative.open_panel(nuke.thisNode())",
                "shiftloomPanel", "Open Shiftloom");
  SetFlags(f, Knob::STARTLINE);
  Tooltip(f, "Open the dockable Shiftloom controls for this node.");
}

// Resolve once on the host thread. Only the opaque key travels with a script.
// Empty means use the existing platform default for this operation.
inline std::string storageFolder(DD::Image::Op& owner, bool repair, const std::string& legacy = {}) {
  namespace fs = std::filesystem;
  auto* root = owner.rootOp();
  if (!root) throw HostAcquireError("Cannot identify the current Nuke project.");
  auto* knob = root->knob("shiftloom_storage_v1");
  const char* text = knob ? knob->get_text() : nullptr;
  const std::string key = text ? text : "";
  // Undo of the first edit restores an empty user knob on Nuke 17.
  if (key.empty() && repair && !legacy.empty()) return legacy;
  const bool inherit = key.empty() || key == "inherit";
  if (!inherit && (key.size() != 32 || key.find_first_not_of("0123456789abcdef") != std::string::npos))
    throw HostAcquireError("Invalid Shiftloom project folder reference.");
  fs::path data;
#ifdef _WIN32
  if (auto* p = _wgetenv(L"LOCALAPPDATA")) data = p;
#else
  if (auto* p = std::getenv("XDG_DATA_HOME")) data = p;
  if (!data.is_absolute())
    if (auto* home = std::getenv("HOME")) data = fs::path(home) / ".local/share";
#endif
  if (!data.is_absolute()) throw HostAcquireError("No user data folder for Shiftloom.");
  const auto file = data / "ShiftloomPlugins" / "storage-v1" / (inherit ? "default.path" : key + ".path");
  if (inherit && !fs::exists(file)) return {};
  std::ifstream in(file, std::ios::binary);
  if (!in) throw HostAcquireError("Storage folder unavailable. Choose a folder again or inherit the default.");
  char buf[4097];
  in.read(buf, sizeof buf);
  const std::string path(buf, static_cast<size_t>(in.gcount()));
  if (in.bad() || path.empty() || path.size() > 4096 || path.find_first_of("\r\n\0", 0, 3) != std::string::npos)
    throw HostAcquireError("Invalid Shiftloom folder setting.");
  if (inherit && path == "builtin") return {};
  const auto base = fs::u8path(path);
  if (!base.is_absolute() || !fs::is_directory(base))
    throw HostAcquireError("Storage folder is missing. Choose it again in Storage.");
  const auto dest = base / (repair ? "results" : "scratch");
  fs::create_directories(dest);
  return dest.u8string();
}

// Nuke owns both the panel and the undoable Root edit. Never copy a local
// folder string into a node or store preferences in a render callback.
inline void storageButton(DD::Image::Knob_Callback f) {
  using namespace DD::Image;
  PyScript_knob(f, R"PY(
def _shiftloom_storage():
    import os, tempfile, uuid, re
    from pathlib import Path
    node, root = nuke.thisNode(), nuke.thisRoot()
    field = 'shiftloom_storage_v1'
    def current():
        k = root.knob(field)
        if k is None:
            return None
        # Saved type 1 user strings can reopen as EvalString_Knob. Read raw text only.
        if k.Class() not in ('String_Knob', 'EvalString_Knob') or k.isAnimated():
            raise ValueError('Unsupported project storage field: ' + k.Class())
        s = k.getText()
        if not s:
            return None
        if s != 'inherit' and not re.fullmatch('[a-f0-9]{32}', s):
            raise ValueError('Invalid project storage reference.')
        return s
    previous = current()
    data = Path(os.environ.get('LOCALAPPDATA' if os.name == 'nt' else 'XDG_DATA_HOME', ''))
    if os.name != 'nt' and not data.is_absolute():
        data = Path.home() / '.local/share'
    if not data.is_absolute():
        raise ValueError('No user data folder.')
    directory = data / 'ShiftloomPlugins' / 'storage-v1'
    default = directory / 'default.path'
    def read(file, missing):
        try:
            with file.open('rb') as stream:
                raw = stream.read(4097)
        except FileNotFoundError:
            return missing
        if not raw or len(raw)>4096 or any(c in raw for c in (0,10,13)):
            raise ValueError('Invalid storage setting.')
        value = raw.decode('utf-8')
        if value == 'builtin' and file == default:
            return ''
        if not Path(value).is_absolute():
            raise ValueError('Invalid storage path.')
        return value
    legacy = node.knob('resultsFolder')
    selected = previous not in (None, 'inherit')
    if selected:
        base, origin = read(directory / (previous+'.path'), None), 'Project'
    else:
        base = read(default, '')
        origin = 'User default' if base else 'Built-in'
    if base is None:
        location = 'Missing local folder reference. Choose Project to relink.'
    elif previous is None and legacy and legacy.getText():
        location = 'Node results folder: ' + legacy.getText()
    elif node.knob('engine') and not legacy and node['engine'].value() != 'Warp / blend' and not node['whole_frames'].value():
        location = origin + ' ' + node['engine'].value() + ' samples: ' + str((Path(base) if base else directory.parent) / 'results' / 'motion-align')
    elif legacy:
        location = origin + ' results: ' + str((Path(base) if base else directory.parent) / 'results')
    else:
        location = origin + ' Face temp: ' + str(Path(base)/'scratch' if base else tempfile.gettempdir()) + ' (matches in script)'
    panel = nuke.Panel('Shiftloom storage', 640)
    panel.addSingleLineInput('Next job', location)
    panel.addEnumerationPulldown('Change', 'Project User-default Inherit Reset-user-default')
    panel.addFilenameSearch('Folder', base or '')
    panel.addButton('Cancel')
    panel.addButton('Apply')
    if not panel.show():
        return
    if nuke.thisRoot() != root or current() != previous:
        raise ValueError('Project changed. Open Storage again.')
    action = panel.value('Change')
    value = 'inherit'
    if action != 'Inherit':
        local = action == 'Project'
        if action == 'Reset-user-default':
            payload = b'builtin'
        else:
            folder = Path(panel.value('Folder'))
            if not folder.is_absolute() or not folder.is_dir():
                raise ValueError('Choose an existing absolute folder.')
            payload = str(folder).encode('utf-8')
            if len(payload)>4080 or any(c in payload for c in (0,10,13)):
                raise ValueError('Invalid folder name or length.')
            for subdir in ('scratch', 'results'):
                child = folder / subdir
                if child.exists() and not child.is_dir():
                    raise ValueError(str(child) + ' is not a folder.')
                with tempfile.TemporaryFile(dir=child if child.exists() else folder):
                    pass
        directory.mkdir(mode=0o700, parents=True, exist_ok=True)
        value = uuid.uuid4().hex
        dest = directory / (value+'.path') if local else default
        tmp = tempfile.NamedTemporaryFile(dir=directory, delete=False)
        try:
            with tmp:
                tmp.write(payload)
                tmp.flush()
                os.fsync(tmp.fileno())
            os.replace(tmp.name, dest)
        finally:
            Path(tmp.name).unlink(missing_ok=True)
        if not local:
            return
    undo = nuke.Undo()
    undo.begin('Shiftloom project folder')
    try:
        if root.knob(field) is None:
            k = nuke.String_Knob(field, '')
            k.setFlag(nuke.INVISIBLE)
            root.addKnob(k)
        root[field].setValue(value)
        if current() != value:
            raise ValueError('Project folder was not applied.')
    except Exception:
        undo.cancel()
        raise
    else:
        undo.end()
try:
    _shiftloom_storage()
except Exception as error:
    nuke.message('Shiftloom storage: ' + str(error))
)PY", "shiftloomStorage", "Storage...");
  SetFlags(f, Knob::STARTLINE);
  Tooltip(f, "Choose a shared user default or a project folder. Inherit clears the project override. Existing results stay where they are.");
}
} // namespace shiftloom::ma::nuke
