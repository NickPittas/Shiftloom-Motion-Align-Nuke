// Build with the .NET Framework compiler and the exact release asset manifest.
using System;
using System.IO;
using System.Diagnostics;
using System.Net;
using System.Text;
using System.Collections.Generic;
using System.Security.Cryptography;
using System.Windows.Forms;
using System.Threading;

class Installer {
    const string Repo = "NickPittas/Shiftloom-Motion-Align-Nuke";
    const string Tag = "shiftloom-ae-windows-2026.12.18.3";
    const string Title = "Shiftloom for After Effects";
    static readonly string root = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"ShiftloomPlugins");
    static string SupportPath(string version) {
        return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles),"Adobe","Adobe After Effects "+version,"Support Files");
    }
    static string support, version, appStage;
    static string DetectVersion(string folder) {
        string exe=Path.Combine(folder,"AfterFX.exe");
        if(!File.Exists(exe)) return null;
        var info=FileVersionInfo.GetVersionInfo(exe);
        int major=info.ProductMajorPart!=0 ? info.ProductMajorPart : info.FileMajorPart;
        return major==26 ? "2026" : major==27 ? "2027" : null;
    }
    static void AddLocation(SortedDictionary<string,string> found,string location) {
        if(String.IsNullOrWhiteSpace(location)) return;
        try {
            string path=Environment.ExpandEnvironmentVariables(location.Trim().Trim('"'));
            if(!Path.IsPathRooted(path)) return;
            if(String.Equals(Path.GetFileName(path),"AfterFX.exe",StringComparison.OrdinalIgnoreCase))
                path=Path.GetDirectoryName(path);
            foreach(string candidate in new[]{path,Path.Combine(path,"Support Files")}) {
                var folder=Path.GetFullPath(candidate).TrimEnd(Path.DirectorySeparatorChar,Path.AltDirectorySeparatorChar);
                string year=DetectVersion(folder);
                if(year!=null) found[folder]=year;
            }
        } catch(Exception e) { Report("Skipped Adobe location: "+e.Message); }
    }
    static void DiscoverRegistry(SortedDictionary<string,string> found,Microsoft.Win32.RegistryView view) {
        using(var machine=Microsoft.Win32.RegistryKey.OpenBaseKey(Microsoft.Win32.RegistryHive.LocalMachine,view)) {
            using(var app=machine.OpenSubKey(@"SOFTWARE\Microsoft\Windows\CurrentVersion\App Paths\AfterFX.exe"))
                if(app!=null) AddLocation(found,app.GetValue("") as string);
            using(var adobe=machine.OpenSubKey(@"SOFTWARE\Adobe\After Effects")) {
                if(adobe==null) return;
                foreach(string name in adobe.GetSubKeyNames()) {
                    if(!name.StartsWith("26.") && !name.StartsWith("27.")) continue;
                    using(var key=adobe.OpenSubKey(name))
                        if(key!=null) AddLocation(found,key.GetValue("InstallPath") as string);
                }
            }
        }
    }
    static bool SelectHost(string requested) {
        var found=new SortedDictionary<string,string>(StringComparer.OrdinalIgnoreCase);
        if(requested!=null) AddLocation(found,requested);
        else {
            foreach(var year in new[]{"2026","2027"}) AddLocation(found,Path.GetFullPath(SupportPath(year)));
            foreach(var view in new[]{Microsoft.Win32.RegistryView.Registry64,Microsoft.Win32.RegistryView.Registry32})
                try { DiscoverRegistry(found,view); }
                catch(Exception e) { Report("Could not read Adobe registry entries: "+e.Message); }
        }
        while(true) {
            var paths=new List<string>(found.Keys);
            if(paths.Count==1) support=paths[0];
            else if(quiet || requested!=null)
                throw new Exception("Specify an After Effects 2026 or 2027 folder with --ae-folder=<path>.");
            else if(paths.Count>1) {
                using(var dialog=new Form { Text=Title, Width=700,Height=195,StartPosition=FormStartPosition.CenterScreen,
                        FormBorderStyle=FormBorderStyle.FixedDialog, MaximizeBox=false,MinimizeBox=false }) {
                    var choices=new ComboBox { Left=16,Top=43,Width=650,DropDownStyle=ComboBoxStyle.DropDownList };
                    foreach(var path in paths) choices.Items.Add("After Effects "+found[path]+"  |  "+path);
                    choices.SelectedIndex=0;
                    var ok=new Button { Left=450,Top=94,Width=104,Text="Continue",DialogResult=DialogResult.OK };
                    var cancel=new Button { Left=562,Top=94,Width=104,Text="Cancel",DialogResult=DialogResult.Cancel };
                    dialog.Controls.AddRange(new Control[]{new Label{Text="Choose the After Effects installation to use.",AutoSize=true,Left=16,Top=16},
                        choices,new Button{Left=16,Top=94,Width=120,Text="Browse...",DialogResult=DialogResult.Retry},ok,cancel});
                    dialog.AcceptButton=ok;
                    dialog.CancelButton=cancel;
                    var answer=dialog.ShowDialog();
                    if(answer==DialogResult.OK) support=paths[choices.SelectedIndex];
                    else if(answer!=DialogResult.Retry) return false;
                }
            }
            if(support!=null) {
                version=found[support];
                return true;
            }
            using(var picker=new FolderBrowserDialog()) {
                picker.Description="Select the Adobe After Effects 2026 or 2027 folder, or its Support Files folder containing AfterFX.exe.";
                picker.ShowNewFolderButton=false;
                if(picker.ShowDialog()!=DialogResult.OK) return false;
                found.Clear();
                AddLocation(found,picker.SelectedPath);
                if(found.Count==0) MessageBox.Show("No supported AfterFX.exe was found there. Choose the After Effects 2026 or 2027 application folder.",Title,MessageBoxButtons.OK,MessageBoxIcon.Warning);
            }
        }
    }
    static readonly string bin = AppDomain.CurrentDomain.BaseDirectory;
    static readonly string id = DateTime.Now.ToString("yyyyMMdd-HHmmss")+"-"+Guid.NewGuid().ToString("N").Substring(0,8);
    static string mirror, stage, backup;
    static bool quiet;
    static Wizard wizard;
    static readonly string panel = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.CommonProgramFilesX86),
        "Adobe","CEP","extensions","com.shiftloom.ae");
    static readonly Stack<Action> undo = new Stack<Action>();
    static void CheckClosed() {
        foreach (var name in new[]{"AfterFX","aerender","aerendercore"})
            if(Process.GetProcessesByName(name).Length>0) throw new Exception("Close After Effects and wait for renders to finish, then run Setup again.");
    }
    static string log, step="Starting setup";
    static readonly object logLock=new object();
    // Lines written before the window exists; they are shown in the window once it is created.
    static readonly List<string> early=new List<string>();
    static readonly object progressLock=new object();
    static double done;
    static int shownPercent=-1;
    static string shownText;
    static void Report(string format,params object[] args) {
        string line=args.Length==0?format:String.Format(format,args);
        lock(logLock) {
            if(log!=null) try { File.AppendAllText(log,line+Environment.NewLine); }
            catch(IOException) { log=null; }
            catch(UnauthorizedAccessException) { log=null; }
            if(wizard!=null) wizard.AddLog(line);
            else if(!quiet) early.Add(line);
        }
    }
    // Keeps the highest overall percentage; the window is updated only when the shown number or text changes.
    static void Progress(double percent,string text) {
        lock(progressLock) {
            if(percent>done) done=percent;
            if(wizard==null) return;
            int whole=(int)done;
            if(whole==shownPercent && text==shownText) return;
            shownPercent=whole;
            shownText=text;
            wizard.UpdateStep(text,whole);
        }
    }
    static void Step(string text) { step=text; Report(text); Progress(done,text); }
    static void StepAt(string text,double percent) { step=text; Report(text); Progress(percent,text); }
    static void ReportDownload(string name,long received,long bytes,long before,long total,int number,int count) {
        Progress(60.0*(before+received)/total,"Downloading "+name+"   "+(received/1048576)+" of "+(bytes/1048576)+" MB"+Environment.NewLine+"Package "+number+" of "+count);
    }
    // onLine, when set, receives every output and error line; lines that do not start with "x " are also logged and kept as detail.
    static void Run(string program,string args,string cwd,Action<string> onLine=null) {
        var info = new ProcessStartInfo(program,args){UseShellExecute=false,WorkingDirectory=cwd,
            RedirectStandardOutput=true,RedirectStandardError=true,CreateNoWindow=true};
        string detail=null;
        using(var p = new Process { StartInfo=info }) {
            p.OutputDataReceived+=(sender,e)=>{
                if(e.Data==null) return;
                if(onLine==null) { Report(e.Data); return; }
                onLine(e.Data);
                if(!e.Data.StartsWith("x ",StringComparison.Ordinal)) { detail=e.Data; Report(e.Data); }
            };
            p.ErrorDataReceived+=(sender,e)=>{
                if(String.IsNullOrWhiteSpace(e.Data)) return;
                if(onLine==null) { detail=e.Data; Report(e.Data); return; }
                onLine(e.Data);
                if(!e.Data.StartsWith("x ",StringComparison.Ordinal)) { detail=e.Data; Report(e.Data); }
            };
            p.Start();
            p.BeginOutputReadLine();
            p.BeginErrorReadLine();
            p.WaitForExit();
            if(p.ExitCode!=0) throw new Exception(Path.GetFileName(program)+" failed ("+p.ExitCode+"). "+detail);
        }
    }
    static void Require(string path) {
        if(!File.Exists(path)||new FileInfo(path).Length==0)
            throw new Exception("Missing or empty file: "+path+". Run the online installer again as the Windows user who runs AE.");
    }
    // Seven steps share the range from..100; each step shows its start value.
    static void Verify(double from) {
        double share=(100-from)/7;
        StepAt("Checking the installed effects and panel",from);
        Require(Path.Combine(support,"AfterFX.exe"));
        var plugins=Path.Combine(support,"Plug-ins","Shiftloom");
        foreach(var name in new[]{"ShiftloomControls.aex","ShiftloomFrameRepairAE.aex","ShiftloomMotionAlign2AE.aex",
            "ShiftloomRetimeAE.aex","rife_worker.py","vfi_worker.py","tools/rife_worker.py","tools/vfi_worker.py","tools/motion_align_face.py","tools/motion-align-face-lock.txt","tools/motion_align_pose.py","tools/motion-align-pose-provenance.txt"})
            Require(Path.Combine(plugins,name));
        foreach(var name in new[]{"CSXS/manifest.xml","META-INF/signatures.xml","index.html","panel.css","panel.js","host/bridge.jsx"})
            Require(Path.Combine(panel,name));
        StepAt("Checking bundled FFmpeg interpolation",from+share*1);
        Run(Path.Combine(plugins,"tools","ffmpeg.exe"),"-hide_banner -loglevel error -h filter=minterpolate",plugins);
        if(!String.IsNullOrEmpty(Environment.GetEnvironmentVariable("SHIFTLOOM_PLUGIN_RUNTIME")))
            throw new Exception("A custom SHIFTLOOM_PLUGIN_RUNTIME overrides the installed runtime.");
        var runtime=Path.Combine(root,"runtime");
        StepAt("Checking bundled Python 3.12.9",from+share*2);
        Require(Path.Combine(runtime,"cpython/python.exe"));
        const string prefix="import sys,os; print(sys.executable,sys.version); assert sys.version_info[:3]==(3,12,9) and os.path.samefile(sys.base_prefix,'cpython'),'Wrong Python environment'; ";
        Run(Path.Combine(runtime,"cpython/python.exe"),"-I -B -c \""+prefix+"print('Python OK')\"",runtime);
        StepAt("Loading the Face and pose models in the bundled environment",from+share*3);
        Require(Path.Combine(runtime,"python/motion-align-face/1.4.0/ready.json"));
        Require(Path.Combine(runtime,"models/motion-align-pose/e356612/pose_landmarker_full.task"));
        var face=Path.Combine(runtime,"python/motion-align-face/1.4.0/venv/Scripts/python.exe");
        Require(face);
        Run(face,"-I -B -c \""+prefix+"import mediapipe as m; m.tasks.vision.FaceLandmarker.create_from_model_path('models/motion-align-face/float16-1/face_landmarker.task').close(); m.tasks.vision.PoseLandmarker.create_from_model_path('models/motion-align-pose/e356612/pose_landmarker_full.task').close(); print('Face and pose models loaded')\"",runtime);
        StepAt("Loading RIFE weights and interpolating a frame on the NVIDIA GPU",from+share*4);
        var rife=Path.Combine(runtime,"python/rife/venv/Scripts/python.exe");
        Require(rife);
        Run(rife,"-I -B -c \""+prefix+
            "import runpy,numpy as np,json,hashlib; w=runpy.run_path(sys.argv[1]); "+
            "m,t,d,i=w['load_runtime']({'runtime_dir':'python/rife','backend':'cuda'}); print(i['device_name']); "+
            "profile=json.load(open('rife-profiles/cuda.json')); assert profile['approved'] and all(profile[k]==i[k] for k in ('backend','source_tree_sha256','runtime_lock_sha256','flownet_sha256','manifest_sha256','adapter','protocol','transport')),'RIFE runtime profile mismatch'; "+
            "assert all(hashlib.sha256(open(f,'rb').read()).hexdigest()==profile['worker_sha256'] for f in sys.argv[1:]),'RIFE worker mismatch'; "+
            "x=t.zeros(1,3,64,64); y=w['run_model'](m,t,d,x,x+1,64,64,0.5); assert y.shape==(64,64,3) and np.isfinite(y).all(); print('RIFE CUDA OK')\" \""+
            Path.Combine(plugins,"rife_worker.py")+"\" \""+Path.Combine(plugins,"tools/rife_worker.py")+"\"",runtime);
        var vfi=Path.Combine(runtime,"python/vfi/venv/Scripts/python.exe");
        Require(vfi);
        int index=5;
        foreach(var vname in new[]{"gimm","bim"}) {
            StepAt("Loading "+(vname=="gimm"?"GIMM-VFI":"BiM-VFI")+" weights and interpolating a frame on the NVIDIA GPU",from+share*index++);
            Run(vfi,"-I -B -c \""+prefix+
                "import runpy,numpy as np,json,hashlib; profile=json.load(open('rife-profiles/"+vname+"-cuda.json')); w=runpy.run_path(sys.argv[1]); "+
                "m,t,d,i=w['load_runtime']({'runtime_dir':'python/vfi','backend':'cuda','model':'"+vname+"'}); print(i['device_name']); "+
                "assert profile['approved'] and all(profile[k]==i[k] for k in ('backend','source_tree_sha256','runtime_lock_sha256','flownet_sha256','manifest_sha256','transport')),'VFI runtime profile mismatch'; "+
                "assert all(hashlib.sha256(open(f,'rb').read()).hexdigest()==profile['worker_sha256'] for f in sys.argv[1:]),'VFI worker mismatch'; "+
                "x=t.zeros(1,3,256,256); y=w['run_model'](m,t,d,x,x+1,256,256,0.5); assert y.shape==(256,256,3) and np.isfinite(y).all(); print('"+vname+" CUDA OK')\" \""+
                Path.Combine(plugins,"vfi_worker.py")+"\" \""+Path.Combine(plugins,"tools/vfi_worker.py")+"\"",runtime);
        }
    }
    static bool Valid(string path,string hash,long size) {
        if(!File.Exists(path) || new FileInfo(path).Length!=size) return false;
        using(var sha=SHA256.Create()) using(var f=File.OpenRead(path))
            return BitConverter.ToString(sha.ComputeHash(f)).Replace("-","").ToLowerInvariant()==hash;
    }
    static string Fetch(string name,string hash,long bytes,long before,long total,int number,int count) {
        // An embedded effects archive lets a trial use the public runtime
        // without ever substituting a previous release's effects.
        using(var embedded=typeof(Installer).Assembly.GetManifestResourceStream(name)) {
            if(embedded!=null) {
                var archive=Path.Combine(stage,name);
                using(var output=File.Create(archive)) embedded.CopyTo(output);
                if(!Valid(archive,hash,bytes)) throw new Exception("Damaged embedded package: "+name);
                Report("Verified embedded package "+name);
                return archive;
            }
        }
        string adjacent=Path.Combine(bin,"packages",name);
        if(mirror==null && File.Exists(adjacent)) {
            if(!Valid(adjacent,hash,bytes)) throw new Exception("Damaged local package: "+name);
            Report("Verified local package "+name);
            return adjacent;
        }
        var dir=Path.Combine(root,"Downloads",Tag);
        Directory.CreateDirectory(dir);
        string file=Path.Combine(dir,name), tmp=Path.Combine(stage,name);
        if(mirror==null && Valid(file,hash,bytes)) {Report("Verified cached package "+name); return file;}
        Report("Downloading {0} ({1:N1} MB)",name,bytes/1000000.0);
        string url=mirror??("https://github.com/"+Repo+"/releases/download/"+Tag+"/");
        // Framework csc builds without an app.config can inherit legacy TLS defaults.
        // SystemDefault lets Windows negotiate TLS with GitHub and its asset host.
        ServicePointManager.SecurityProtocol=SecurityProtocolType.SystemDefault;
        using(var client=new WebClient()) {
            client.Headers[HttpRequestHeader.UserAgent]="Shiftloom-Installer";
            try {
                using(var input=client.OpenRead(url+name))
                using(var output=File.Create(tmp)) {
                    var buffer=new byte[131072];
                    int n; long received=0;
                    while((n=input.Read(buffer,0,buffer.Length))>0) {
                        output.Write(buffer,0,n);
                        received+=n;
                        if(received>bytes) throw new InvalidDataException("Unexpected download size for "+name);
                        ReportDownload(name,received,bytes,before,total,number,count);
                    }
                }
            }
            catch(WebException e) {
                string curl=Path.Combine(Environment.SystemDirectory,"curl.exe");
                if(mirror!=null || !File.Exists(curl))
                    throw new Exception("Could not download "+name+" ("+e.Status+"). "+e.Message,e);
                // Retry using the Windows downloader without user config or credentials.
                Report("Retrying "+name+" with Windows HTTPS ("+e.Status+").");
                System.Threading.Timer poll=null;
                try {
                    poll=new System.Threading.Timer(delegate {
                        try { ReportDownload(name,Math.Min(new FileInfo(tmp).Length,bytes),bytes,before,total,number,count); }
                        catch(IOException) {}
                        catch(UnauthorizedAccessException) {}
                    },null,500,500);
                    Run(curl,"-q --silent --show-error --fail --location --proto =https --proto-redir =https --retry 2 --output "+name+" "+url+name,stage);
                } catch(Exception retry) {
                    throw new Exception("Could not download "+name+". "+e.Message+" "+retry.Message,retry);
                } finally {
                    if(poll!=null) poll.Dispose();
                }
            }
        }
        if(!Valid(tmp,hash,bytes)) throw new Exception("Download verification failed for "+name);
        if(Valid(file,hash,bytes)) { File.Delete(tmp); return file; }
        if(File.Exists(file)) File.Move(file,file+"."+id+".old");
        File.Move(tmp,file);
        return file;
    }
    static void Move(string from,string to) {
        Directory.CreateDirectory(Path.GetDirectoryName(to));
        if(Directory.Exists(from)) Directory.Move(from,to);
        else File.Move(from,to);
        undo.Push(delegate {if(Directory.Exists(to)) Directory.Move(to,from); else File.Move(to,from);});
    }
    static void Swap(string item,string destination,string saved,string source=null) {
        if(File.Exists(destination)||Directory.Exists(destination)) {
            if((File.GetAttributes(destination)&FileAttributes.ReparsePoint)!=0)
                throw new Exception("Linked installation path: "+destination);
            Move(destination,Path.Combine(saved,item));
        }
        Move(Path.Combine(source??stage,item),destination);
    }
    static void Install() {
        CheckClosed();
        if(DetectVersion(support)!=version) throw new Exception("The selected After Effects installation changed. Run setup again.");
        if(!String.IsNullOrEmpty(Environment.GetEnvironmentVariable("SHIFTLOOM_PLUGIN_RUNTIME")))
            throw new Exception("A custom SHIFTLOOM_PLUGIN_RUNTIME is set. Setup manages the default runtime only.");
        Directory.CreateDirectory(root);
        stage=Path.Combine(root,"setup-"+id);
        Directory.CreateDirectory(stage);
        backup=Path.Combine(root,"Backups",id);
        var appBackup=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles),"Shiftloom","Backups","AE"+version,id);
        // Keep both application moves and rollback on the destination volume.
        if(!String.Equals(Path.GetPathRoot(support),Path.GetPathRoot(appBackup),StringComparison.OrdinalIgnoreCase))
            appBackup=Path.Combine(Directory.GetParent(support).FullName,"Shiftloom Backups","AE"+version,id);
        appStage=stage;
        if(!String.Equals(Path.GetPathRoot(support),Path.GetPathRoot(stage),StringComparison.OrdinalIgnoreCase)) {
            appStage=appBackup+".staging";
            Directory.CreateDirectory(appStage);
        }
        var runtime=Path.Combine(root,"runtime");
        StepAt("Downloading and verifying packages",0);
        var rows=new List<string[]>();
        using(var sr=new StreamReader(typeof(Installer).Assembly.GetManifestResourceStream("assets.txt"))) {
            string line;
            while((line=sr.ReadLine())!=null) rows.Add(line.Split(' '));
        }
        long total=0;
        foreach(var row in rows) total+=long.Parse(row[1]);
        var packages=new List<string>();
        var sizes=new List<long>();
        long before=0;
        for(int i=0;i<rows.Count;i++) {
            var row=rows[i];
            long bytes=long.Parse(row[1]);
            packages.Add(Fetch(row[0],row[2],bytes,before,total,i+1,rows.Count));
            sizes.Add(bytes);
            before+=bytes;
            Progress(60.0*before/total,"Verified "+row[0]);
        }
        // Unpacking spans 60-88, split by package size. Each "x " line from tar moves the bar by one entry.
        long unpacked=0;
        for(int i=0;i<packages.Count;i++) {
            string file=packages[i], name=Path.GetFileName(file);
            double start=60.0+28.0*unpacked/total, end=60.0+28.0*(unpacked+sizes[i])/total;
            unpacked+=sizes[i];
            int count;
            using(var zip=System.IO.Compression.ZipFile.OpenRead(file)) count=zip.Entries.Count;
            int n=0;
            var gate=new object();
            Action<string> onLine=delegate(string data) {
                if(!data.StartsWith("x ",StringComparison.Ordinal)) return;
                lock(gate) {
                    if(n<count) n++;
                    Progress(start+(end-start)*n/count,"Unpacking "+name+"   "+n+" of "+count+" files");
                }
            };
            Step("Extracting "+name);
            Run(Path.Combine(Environment.SystemDirectory,"tar.exe"),"-xvf \""+file+"\"",name=="ae2026-effects.zip"?appStage:stage,onLine);
            Progress(end,"Unpacked "+name+"   "+n+" of "+count+" files");
            Report("Unpacked "+name+" ("+n+" files)");
        }
        foreach(string env in new[]{"motion-align-face/1.4.0","rife","vfi"}) {
            string venv=Path.Combine(stage,"runtime","python",env,"venv");
            if(!File.Exists(Path.Combine(venv,"Scripts","python.exe"))) throw new Exception("Missing "+env+" interpreter");
            File.WriteAllText(Path.Combine(venv,"pyvenv.cfg"),"home = "+Path.Combine(runtime,"cpython")+"\ninclude-system-site-packages = false\nversion = 3.12.9\n",new UTF8Encoding(false));
        }
        CheckClosed();
        StepAt("Installing runtime. Previous files go to "+backup,88);
        foreach(var key in new[]{"cpython","models/motion-align-face/float16-1","models/motion-align-pose/e356612","python/motion-align-face/1.4.0","python/rife","python/vfi","rife-profiles/cuda.json","rife-profiles/cpu.json","rife-profiles/gimm-cuda.json","rife-profiles/bim-cuda.json"})
            Swap("runtime/"+key,Path.Combine(runtime,key),backup);
        CheckClosed();
        StepAt("Installing effects and panel. Previous files go to "+appBackup,90);
        Swap("plugins",Path.Combine(support,"Plug-ins","Shiftloom"),appBackup,appStage);
        var oldPanel=Path.Combine(support,"Scripts","ScriptUI Panels","Shiftloom.jsx");
        if(File.Exists(oldPanel)) Move(oldPanel,Path.Combine(appBackup,"Shiftloom.jsx"));
        StepAt("Installing the signed Shiftloom extension",91);
        var cepBackup=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.CommonProgramFilesX86),"Shiftloom","Backups",id);
        var cepStage=Path.Combine(cepBackup,"staging");
        Directory.CreateDirectory(cepStage);
        try {
            var extension=Path.Combine(cepStage,"extension");
            System.IO.Compression.ZipFile.ExtractToDirectory(Path.Combine(appStage,"Shiftloom.zxp"),extension);
            Require(Path.Combine(extension,"META-INF","signatures.xml"));
            Require(Path.Combine(extension,"CSXS","manifest.xml"));
            Swap("extension",panel,cepBackup,cepStage);
            File.Delete(Path.Combine(appStage,"Shiftloom.zxp"));
        } finally {
            try {Directory.Delete(cepStage,true);} catch(Exception) {Report("Retained staging folder: "+cepStage);}
        }
        Verify(92);
        undo.Clear();
        // The new version works: the previous runtime and the downloaded packages are no longer needed.
        Step("Removing the previous version's AI tools and the downloaded packages");
        Discard(backup);
        Discard(Path.Combine(root,"Downloads"));
    }
    // rd handles the long paths of the AI tools. A leftover folder never fails a finished installation.
    static void Discard(string folder) {
        if(!Directory.Exists(folder)) return;
        try { Run(Path.Combine(Environment.SystemDirectory,"cmd.exe"),"/d /c rd /s /q \"\\\\?\\"+folder+"\"",root); }
        catch(Exception e) { Report(e.Message); }
        Report((Directory.Exists(folder)?"Could not remove all of ":"Removed ")+folder);
    }
    [STAThread] static int Main(string[] args) {
#if CHECK_ONLY
        bool checkOnly=true;
#else
        bool checkOnly=false;
#endif
        Application.EnableVisualStyles();
        log=Path.Combine(Path.GetTempPath(),"Shiftloom-AE-"+id+".log");
        Report("Windows account: "+Environment.UserName+"  Runtime: "+root+"  Release: "+Tag);
        Report("Log: "+log);
        string requested=null;
        Report(Title+"\nMotion Align 2   |   Frame Repair   |   Shiftloom Retimer   |   Shiftloom panel\n");
        try {
            foreach(var arg in args) {
                if(arg=="--quiet") quiet=true;
                else if(arg.StartsWith("--ae-folder=")) requested=arg.Substring("--ae-folder=".Length);
                else if(arg.StartsWith("--mirror=http://127.0.0.1:")) {
                    var uri=new Uri(arg.Substring(9));
                    if(uri.Host!="127.0.0.1" || !uri.AbsoluteUri.EndsWith("/")) throw new Exception("Invalid local mirror");
                    mirror=uri.AbsoluteUri;
                } else throw new Exception("Unknown installer argument");
            }
            Step("Locating After Effects");
            if(!SelectHost(requested)) return 2;
            Report("After Effects "+version+" folder: "+support);
            Action perform=delegate {
                try {
            bool first;
            using(var m=new Mutex(true,@"Global\Shiftloom-AE2026-Setup",out first)) {
                if(!first) throw new Exception("Another Shiftloom installer is running.");
                try { if(checkOnly) Verify(0); else Install(); }
                catch {
                    if(undo.Count>0) Report("Restoring previous installation");
                    while(undo.Count>0) {
                        try {undo.Pop()();}
                        catch(Exception ex) {Report("Restore failed: "+ex.Message);}
                    }
                    throw;
                }
            }
            if(appStage!=null && appStage!=stage) try { Directory.Delete(appStage); } catch(Exception) { Report("Staging folder retained at "+appStage); }
            if(stage!=null) try { Directory.Delete(stage,true); } catch(Exception) { Report("Empty staging folders retained at "+stage); }
            string done="After Effects "+version+"\n"+support+"\n\n"+(checkOnly?"Installation checks passed.":"Installation complete.")+
                "\n\nEffects and panel files found.\nBundled Python 3.12.9 and Face model loaded.\nRIFE CUDA interpolated a frame.\n\nOpen Window > Extensions > Shiftloom in After Effects. Analysis inside AE has not been tested by Setup.";

            Report(done);
                } catch(Exception e) {
                    Report(step+" - "+e.Message);
                    throw new Exception(step+Environment.NewLine+e.Message,e);
                }
            };
            if(!quiet) {
                using(wizard=new Wizard(checkOnly,version,support,log,perform)) {
                    lock(logLock) {
                        foreach(var line in early) wizard.AddLog(line);
                        early.Clear();
                    }
                    return wizard.RunWizard();
                }
            }
            perform();
            return 0;
        } catch(Exception e) {
            Report(e.Message);
            if(!quiet) MessageBox.Show((checkOnly?"Check failed":"Setup failed")+" during "+step+".\n\n"+e.Message+"\n\nLog: "+log,Title,MessageBoxButtons.OK,MessageBoxIcon.Error);
            return 1;
        }
    }
}
