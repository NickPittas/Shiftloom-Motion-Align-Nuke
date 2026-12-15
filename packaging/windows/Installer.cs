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
    const string Tag = "ae-2026-windows-c7dca8cf";
    const string Title = "Shiftloom for After Effects 2026";
    static readonly string root = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"ShiftloomPlugins");
    static readonly string support = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles),"Adobe","Adobe After Effects 2026","Support Files");
    static readonly string bin = AppDomain.CurrentDomain.BaseDirectory;
    static readonly string id = DateTime.Now.ToString("yyyyMMdd-HHmmss")+"-"+Guid.NewGuid().ToString("N").Substring(0,8);
    static string mirror, stage, backup;
    static bool quiet;
    static readonly Stack<Action> undo = new Stack<Action>();
    static void CheckClosed() {
        foreach (var name in new[]{"AfterFX","aerender","aerendercore"})
            if(Process.GetProcessesByName(name).Length>0) throw new Exception("Close After Effects and wait for renders to finish, then run Setup again.");
    }
    static string log, step="Starting setup";
    static readonly object logLock=new object();
    static void Report(string format,params object[] args) {
        string line=args.Length==0?format:String.Format(format,args);
        lock(logLock) {
            try { Console.WriteLine(line); } catch(IOException) {}
            if(log!=null) try { File.AppendAllText(log,line+Environment.NewLine); }
            catch(IOException) { log=null; }
            catch(UnauthorizedAccessException) { log=null; }
        }
    }
    static void Step(string text) { step=text; Report(text); }
    static void Run(string program,string args,string cwd) {
        var info = new ProcessStartInfo(program,args){UseShellExecute=false,WorkingDirectory=cwd,
            RedirectStandardOutput=true,RedirectStandardError=true,CreateNoWindow=true};
        string detail=null;
        using(var p = new Process { StartInfo=info }) {
            p.OutputDataReceived+=(sender,e)=>{if(e.Data!=null)Report(e.Data);};
            p.ErrorDataReceived+=(sender,e)=>{if(!String.IsNullOrWhiteSpace(e.Data)){detail=e.Data;Report(e.Data);}};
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
    static void Verify() {
        Step("Checking the installed effects and panel");
        Require(Path.Combine(support,"AfterFX.exe"));
        var plugins=Path.Combine(support,"Plug-ins","Shiftloom");
        foreach(var name in new[]{"ShiftloomControls.aex","ShiftloomFrameRepairAE.aex","ShiftloomMotionAlign2AE.aex",
            "ShiftloomRetimeAE.aex","rife_worker.py","tools/rife_worker.py","tools/motion_align_face.py","tools/motion-align-face-lock.txt"})
            Require(Path.Combine(plugins,name));
        Require(Path.Combine(support,"Scripts","ScriptUI Panels","Shiftloom.jsx"));
        if(!String.IsNullOrEmpty(Environment.GetEnvironmentVariable("SHIFTLOOM_PLUGIN_RUNTIME")))
            throw new Exception("A custom SHIFTLOOM_PLUGIN_RUNTIME overrides the installed runtime.");
        var runtime=Path.Combine(root,"runtime");
        Step("Checking bundled Python 3.12.9");
        Require(Path.Combine(runtime,"cpython/python.exe"));
        const string prefix="import sys,os; print(sys.executable,sys.version); assert sys.version_info[:3]==(3,12,9) and os.path.samefile(sys.base_prefix,'cpython'),'Wrong Python environment'; ";
        Run(Path.Combine(runtime,"cpython/python.exe"),"-I -B -c \""+prefix+"print('Python OK')\"",runtime);
        Step("Loading the Face model in the bundled environment");
        Require(Path.Combine(runtime,"python/motion-align-face/1.4.0/ready.json"));
        var face=Path.Combine(runtime,"python/motion-align-face/1.4.0/venv/Scripts/python.exe");
        Require(face);
        Run(face,"-I -B -c \""+prefix+"import mediapipe as m; m.tasks.vision.FaceLandmarker.create_from_model_path('models/motion-align-face/float16-1/face_landmarker.task').close(); print('Face OK')\"",runtime);
        Step("Loading RIFE weights and interpolating a frame on the NVIDIA GPU");
        var rife=Path.Combine(runtime,"python/rife/venv/Scripts/python.exe");
        Require(rife);
        Run(rife,"-I -B -c \""+prefix+
            "import runpy,numpy as np,json,hashlib; w=runpy.run_path(sys.argv[1]); "+
            "m,t,d,i=w['load_runtime']({'runtime_dir':'python/rife','backend':'cuda'}); print(i['device_name']); "+
            "profile=json.load(open('rife-profiles/cuda.json')); assert profile['approved'] and all(profile[k]==i[k] for k in ('backend','source_tree_sha256','runtime_lock_sha256','flownet_sha256','manifest_sha256','adapter','protocol','transport')),'RIFE runtime profile mismatch'; "+
            "assert all(hashlib.sha256(open(f,'rb').read()).hexdigest()==profile['worker_sha256'] for f in sys.argv[1:]),'RIFE worker mismatch'; "+
            "x=t.zeros(1,3,64,64); y=w['run_model'](m,t,d,x,x+1,64,64,0.5); assert y.shape==(64,64,3) and np.isfinite(y).all(); print('RIFE CUDA OK')\" \""+
            Path.Combine(plugins,"rife_worker.py")+"\" \""+Path.Combine(plugins,"tools/rife_worker.py")+"\"",runtime);
    }
    static bool Valid(string path,string hash,long size) {
        if(!File.Exists(path) || new FileInfo(path).Length!=size) return false;
        using(var sha=SHA256.Create()) using(var f=File.OpenRead(path))
            return BitConverter.ToString(sha.ComputeHash(f)).Replace("-","").ToLowerInvariant()==hash;
    }
    static string Fetch(string name,string hash,long bytes) {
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
            try {client.DownloadFile(url+name,tmp);}
            catch(WebException e) {
                string curl=Path.Combine(Environment.SystemDirectory,"curl.exe");
                if(mirror!=null || !File.Exists(curl))
                    throw new Exception("Could not download "+name+" ("+e.Status+"). "+e.Message,e);
                // Retry using the Windows downloader without user config or credentials.
                Report("Retrying "+name+" with Windows HTTPS ("+e.Status+").");
                try {
                    Run(curl,"-q --silent --show-error --fail --location --proto =https --proto-redir =https --retry 2 --output "+name+" "+url+name,stage);
                } catch(Exception retry) {
                    throw new Exception("Could not download "+name+". "+e.Message+" "+retry.Message,retry);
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
    static void Swap(string item,string destination,string saved) {
        if(File.Exists(destination)||Directory.Exists(destination)) {
            if((File.GetAttributes(destination)&FileAttributes.ReparsePoint)!=0)
                throw new Exception("Linked installation path: "+destination);
            Move(destination,Path.Combine(saved,item));
        }
        Move(Path.Combine(stage,item),destination);
    }
    static void Install() {
        CheckClosed();
        if(!File.Exists(Path.Combine(support,"AfterFX.exe"))) throw new Exception("After Effects 2026 was not found in "+support);
        if(!String.IsNullOrEmpty(Environment.GetEnvironmentVariable("SHIFTLOOM_PLUGIN_RUNTIME")))
            throw new Exception("A custom SHIFTLOOM_PLUGIN_RUNTIME is set. Setup manages the default runtime only.");
        Directory.CreateDirectory(root);
        stage=Path.Combine(root,"setup-"+id);
        Directory.CreateDirectory(stage);
        backup=Path.Combine(root,"Backups",id);
        var appBackup=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles),"Shiftloom","Backups","AE2026",id);
        var runtime=Path.Combine(root,"runtime");
        Step("Downloading and verifying packages");
        var packages=new List<string>();
        using(var sr=new StreamReader(typeof(Installer).Assembly.GetManifestResourceStream("assets.txt"))) {
            string line;
            while((line=sr.ReadLine())!=null) {
                var row=line.Split(' ');
                packages.Add(Fetch(row[0],row[2],long.Parse(row[1])));
            }
        }
        foreach(var file in packages) {
            Step("Extracting "+Path.GetFileName(file));
            Run(Path.Combine(Environment.SystemDirectory,"tar.exe"),"-xf \""+file+"\"",stage);
        }
        foreach(string env in new[]{"motion-align-face/1.4.0","rife"}) {
            string venv=Path.Combine(stage,"runtime","python",env,"venv");
            if(!File.Exists(Path.Combine(venv,"Scripts","python.exe"))) throw new Exception("Missing "+env+" interpreter");
            File.WriteAllText(Path.Combine(venv,"pyvenv.cfg"),"home = "+Path.Combine(runtime,"cpython")+"\ninclude-system-site-packages = false\nversion = 3.12.9\n",new UTF8Encoding(false));
        }
        CheckClosed();
        Step("Installing runtime. Previous files go to "+backup);
        foreach(var key in new[]{"cpython","models/motion-align-face/float16-1","python/motion-align-face/1.4.0","python/rife","rife-profiles/cuda.json","rife-profiles/cpu.json"})
            Swap("runtime/"+key,Path.Combine(runtime,key),backup);
        CheckClosed();
        Step("Installing effects and panel. Previous files go to "+appBackup);
        Swap("plugins",Path.Combine(support,"Plug-ins","Shiftloom"),appBackup);
        Swap("Shiftloom.jsx",Path.Combine(support,"Scripts","ScriptUI Panels","Shiftloom.jsx"),appBackup);
        Verify();
        undo.Clear();
    }
    [STAThread] static int Main(string[] args) {
#if CHECK_ONLY
        bool checkOnly=true;
#else
        bool checkOnly=false;
#endif
        log=Path.Combine(Path.GetTempPath(),"Shiftloom-AE-"+id+".log");
        Report("Windows account: "+Environment.UserName+"  Runtime: "+root+"  Release: "+Tag);
        Report("Log: "+log);
        Report(Title+"\nMotion Align 2   |   Frame Repair   |   RIFE Retimer   |   Shiftloom panel\n");
        try {
            foreach(var arg in args) {
                if(arg=="--quiet") quiet=true;
                else if(arg.StartsWith("--mirror=http://127.0.0.1:")) {
                    var uri=new Uri(arg.Substring(9));
                    if(uri.Host!="127.0.0.1" || !uri.AbsoluteUri.EndsWith("/")) throw new Exception("Invalid local mirror");
                    mirror=uri.AbsoluteUri;
                } else throw new Exception("Unknown installer argument");
            }
            bool first;
            using(var m=new Mutex(true,@"Global\Shiftloom-AE2026-Setup",out first)) {
                if(!first) throw new Exception("Another Shiftloom installer is running.");
                try { if(checkOnly) Verify(); else Install(); }
                catch {
                    if(undo.Count>0) Report("Restoring previous installation");
                    while(undo.Count>0) {
                        try {undo.Pop()();}
                        catch(Exception ex) {Report("Restore failed: "+ex.Message);}
                    }
                    throw;
                }
            }
            if(stage!=null) try { Directory.Delete(stage,true); } catch(Exception) { Report("Empty staging folders retained at "+stage); }
            string done=(checkOnly?"Installation checks passed.":"Installation complete.")+
                "\n\nEffects and panel files found.\nBundled Python 3.12.9 and Face model loaded.\nRIFE CUDA interpolated a frame.\n\nOpen Window > Shiftloom.jsx in After Effects. Analysis inside AE has not been tested by Setup.";
            if(!quiet) MessageBox.Show(done+"\n\nLog: "+log,Title,MessageBoxButtons.OK,MessageBoxIcon.Information);
            Report(done);
            return 0;
        } catch(Exception e) {
            Report(e.ToString());
            if(!quiet) MessageBox.Show((checkOnly?"Check failed":"Setup failed")+" during "+step+".\n\n"+e.Message+"\n\nLog: "+log,Title,MessageBoxButtons.OK,MessageBoxIcon.Error);
            return 1;
        }
    }
}
