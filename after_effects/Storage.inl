// Shared by the two AE adapters. Host scripting is confined to button actions.
// Resolve once before work begins. Render always uses the saved manifest.
namespace storage {
namespace fs = std::filesystem;
namespace store = shiftloom::store;

std::string script(PF_InData* in, const std::string& code) {
  SuiteRef<AEGP_UtilitySuite6> util(in->pica_basicP, kAEGPUtilitySuite, kAEGPUtilitySuiteVersion6);
  SuiteRef<AEGP_MemorySuite1> mem(in->pica_basicP, kAEGPMemorySuite, kAEGPMemorySuiteVersion1);
  if (!util || !mem) refuse("AE storage services are unavailable.");
  AEGP_MemHandle value = nullptr, error = nullptr;
  const auto rc = util->AEGP_ExecuteScript(g_pluginId, code.c_str(), FALSE, &value, &error);
  struct Cleanup {
    const AEGP_MemorySuite1* mem;
    AEGP_MemHandle value, error;
    bool locked = false;
    ~Cleanup() {
      if (locked) mem->AEGP_UnlockMemHandle(value);
      if (value) mem->AEGP_FreeMemHandle(value);
      if (error) mem->AEGP_FreeMemHandle(error);
    }
  } cleanup{mem.get(), value, error};
  AEGP_MemSize size = 0;
  if (rc || !value || (error && (mem->AEGP_GetMemHandleSize(error, &size) || size > 1)) ||
      mem->AEGP_GetMemHandleSize(value, &size) || !size || size > 8192)
    refuse("AE could not read or update the Shiftloom storage preference.");
  void* data = nullptr;
  if (mem->AEGP_LockMemHandle(value, &data) || !data) refuse("AE storage response unavailable.");
  cleanup.locked = true;
  auto* p = static_cast<const char*>(data);
  return std::string(p, std::find(p, p + size, '\0'));
}

// Only a random reference goes into project metadata. File paths live in the
// user's per-machine storage-v1 directory, in the same format as Nuke.
const char* metadata = R"JS((function(){
 var ns="https://shiftloom.app/storage/1.0/", tag="folderRef", project=app.project;
 function read(){
   if(project.xmpPacket.indexOf(ns)<0)return "inherit";
   if(!ExternalObject.AdobeXMPScript)ExternalObject.AdobeXMPScript=new ExternalObject("lib:AdobeXMPScript");
   var m=new XMPMeta(project.xmpPacket),v=m.getProperty(ns,tag);
   return v===undefined?"inherit":String(v);
 }
)JS";

std::string reference(PF_InData* in) {
  auto key = script(in, std::string(metadata) + "return read();})()");
  if (key != "inherit" && (key.size() != 32 || key.find_first_not_of("0123456789abcdef") != std::string::npos))
    refuse("Invalid Shiftloom project folder reference.");
  return key;
}

fs::path directory() { return fs::u8path(store::defaultResultsRoot()).parent_path() / "storage-v1"; }

fs::path read(const std::string& key) {
  auto file = directory() / (key == "inherit" ? "default.path" : key + ".path");
  if (key == "inherit" && !fs::exists(file)) return {};
  std::ifstream input(file, std::ios::binary);
  if (!input) refuse("Storage reference missing. Choose a project folder again or inherit the default.");
  char buf[4097];
  input.read(buf, sizeof buf);
  std::string path(buf, static_cast<size_t>(input.gcount()));
  if (input.bad() || path.empty() || path.size() > 4096 || path.find_first_of("\r\n\0", 0, 3) != std::string::npos)
    refuse("Invalid Shiftloom folder setting.");
  if (key == "inherit" && path == "builtin") return {};
  auto base = fs::u8path(path);
  if (!base.is_absolute() || !fs::is_directory(base)) refuse("Storage folder missing. Choose it again in Storage.");
  return base;
}

struct Destination {
  std::string results, scratch;
};
Destination capture(PF_InData* in, bool scratch) {
  const auto base = read(reference(in));
  if (base.empty()) return {store::defaultResultsRoot(), {}};
  if (scratch) fs::create_directories(base / "scratch");
  return {(base / "results").u8string(), (base / "scratch").u8string()};
}

void write(const std::string& key, const std::string& value) {
  auto dir = directory();
  fs::create_directories(dir);
  const bool global = key == "inherit";
  auto dest = dir / (global ? "default.path" : key + ".path");
  auto tmp = dir / (store::detail::newUuid() + ".tmp");
  HANDLE file = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) refuse("Cannot create storage preference.");
  DWORD n = 0;
  bool ok = WriteFile(file, value.data(), static_cast<DWORD>(value.size()), &n, nullptr) && n == value.size() &&
            FlushFileBuffers(file);
  if (!CloseHandle(file) || !ok ||
      !MoveFileExW(tmp.c_str(), dest.c_str(), MOVEFILE_WRITE_THROUGH | (global ? MOVEFILE_REPLACE_EXISTING : 0))) {
    DeleteFileW(tmp.c_str());
    refuse("Could not save storage preference.");
  }
}

void edit(PF_InData* in) {
  const auto old = reference(in);
  std::string current;
  try {
    auto base = read(old);
    current = base.empty() ? "Built-in" : old == "inherit" ? "User default" : "Project";
    current +=
        "   |   Next results folder\n" + (base.empty() ? store::defaultResultsRoot() : (base / "results").u8string());
    current += "\nFace scratch   " + (base.empty() ? fs::temp_directory_path() : (base / "scratch")).u8string();
  } catch (const std::exception&) {
    current = "Folder unavailable. Choose a replacement.";
  }
  // Quote the label as UTF-8 percent escapes, never as executable path text.
  std::string label;
  for (unsigned char ch : current) {
    constexpr char digits[] = "0123456789ABCDEF";
    label += '%';
    label += digits[ch >> 4];
    label += digits[ch & 15];
  }
  auto choice = script(in, std::string(metadata) + "var label=decodeURIComponent('" + label + "');" + R"JS(
    var w=new Window("dialog","Shiftloom storage");
    w.alignChildren="fill";
    var s=w.add("statictext",undefined,label,{multiline:true});s.preferredSize=[460,86];
    var mode=w.add("dropdownlist",undefined,["Choose project folder","Choose user default","Inherit user default","Reset user default"]);
    mode.selection=0;
    var row=w.add("group");row.add("button",undefined,"Cancel",{name:"cancel"});row.add("button",undefined,"Apply",{name:"ok"});
    if(w.show()!==1)return "cancel";
    var i=mode.selection.index, path="";
    if(i<2){var f=Folder.selectDialog("Choose a Shiftloom base folder");if(!f)return "cancel";path=f.fsName;}
    if(project.rootFolder.id!==app.project.rootFolder.id || read()!==")JS" +
                               old + R"JS(")return "stale";
    return String(i)+path;
  })())JS");
  if (choice == "cancel") return;
  if (choice.empty() || choice[0] < '0' || choice[0] > '3' || old != reference(in))
    refuse("Project changed. Open Storage again.");
  char action = choice[0];
  if (action == '3') {
    write("inherit", "builtin");
    return;
  }
  std::string key = "inherit";
  if (action == '0' || action == '1') {
    auto path = choice.substr(1);
    auto base = fs::u8path(path);
    if (!base.is_absolute() || path.size() > 4080 || !fs::is_directory(base))
      refuse("Choose an existing storage folder.");
    for (auto name : {"scratch", "results"}) {
      auto child = base / name;
      if (fs::exists(child) && !fs::is_directory(child)) refuse("Storage destination is not a folder.");
      auto probe = (fs::exists(child) ? child : base) / store::detail::newUuid();
      HANDLE h = CreateFileW(probe.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW, FILE_FLAG_DELETE_ON_CLOSE,
                             nullptr);
      if (h == INVALID_HANDLE_VALUE || !CloseHandle(h)) refuse("Storage destination is not writable.");
    }
    if (action == '1') {
      write("inherit", path);
      return;
    }
    key = store::detail::newUuid();
    key.erase(std::remove(key.begin(), key.end(), '-'), key.end());
    write(key, path);
  }
  if (key == old) return;
  auto result = script(in, std::string(metadata) + "var key='" + key + "';" + R"JS(
    if(!ExternalObject.AdobeXMPScript)ExternalObject.AdobeXMPScript=new ExternalObject("lib:AdobeXMPScript");
    XMPMeta.registerNamespace(ns,"shiftloom");
    var m=new XMPMeta(project.xmpPacket);
    if(key==="inherit")m.deleteProperty(ns,tag);else m.setProperty(ns,tag,key);
    app.beginUndoGroup("Shiftloom storage");
    try{project.xmpPacket=m.serialize();}finally{app.endUndoGroup();}
    return read();
  })())JS");
  if (result != key) refuse("AE could not confirm the project folder. Check Storage.");
}
}  // namespace storage
