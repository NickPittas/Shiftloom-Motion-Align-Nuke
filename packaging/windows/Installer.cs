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
    static void Run(string program,string args,string cwd) {
        var info = new ProcessStartInfo(program,args){UseShellExecute=false,WorkingDirectory=cwd};
        using(var p = Process.Start(info)) {
            p.WaitForExit();
            if(p.ExitCode!=0) throw new Exception(Path.GetFileName(program)+" failed ("+p.ExitCode+"). Check the messages above.");
        }
    }
    static bool Valid(string path,string hash,long size) {
        if(!File.Exists(path) || new FileInfo(path).Length!=size) return false;
        using(var sha=SHA256.Create()) using(var f=File.OpenRead(path))
            return BitConverter.ToString(sha.ComputeHash(f)).Replace("-","").ToLowerInvariant()==hash;
    }
    static string Fetch(string name,string hash,long bytes) {
        string adjacent=Path.Combine(bin,"packages",name);
        if(mirror==null && File.Exists(adjacent)) {
            if(!Valid(adjacent,hash,bytes)) throw new Exception("Damaged local package: "+name);
            Console.WriteLine("Verified local package "+name);
            return adjacent;
        }
        var dir=Path.Combine(root,"Downloads",Tag);
        Directory.CreateDirectory(dir);
        string file=Path.Combine(dir,name), tmp=Path.Combine(stage,name);
        if(mirror==null && Valid(file,hash,bytes)) {Console.WriteLine("Verified cached package "+name); return file;}
        Console.WriteLine("Downloading {0} ({1:N1} MB)",name,bytes/1000000.0);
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
                Console.WriteLine("Retrying "+name+" with Windows HTTPS ("+e.Status+").");
                try {
                    Run(curl,"-q --fail --location --proto =https --proto-redir =https --retry 2 --output "+name+" "+url+name,stage);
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
        var packages=new List<string>();
        using(var sr=new StreamReader(typeof(Installer).Assembly.GetManifestResourceStream("assets.txt"))) {
            string line;
            while((line=sr.ReadLine())!=null) {
                var row=line.Split(' ');
                packages.Add(Fetch(row[0],row[2],long.Parse(row[1])));
            }
        }
        foreach(var file in packages) {
            Console.WriteLine("Extracting "+Path.GetFileName(file));
            Run(Path.Combine(Environment.SystemDirectory,"tar.exe"),"-xf \""+file+"\"",stage);
        }
        foreach(string env in new[]{"motion-align-face/1.4.0","rife"}) {
            string venv=Path.Combine(stage,"runtime","python",env,"venv");
            if(!File.Exists(Path.Combine(venv,"Scripts","python.exe"))) throw new Exception("Missing "+env+" interpreter");
            File.WriteAllText(Path.Combine(venv,"pyvenv.cfg"),"home = "+Path.Combine(runtime,"cpython")+"\ninclude-system-site-packages = false\nversion = 3.12.9\n",new UTF8Encoding(false));
        }
        CheckClosed();
        Console.WriteLine("Installing runtime. Previous files go to "+backup);
        foreach(var key in new[]{"cpython","models/motion-align-face/float16-1","python/motion-align-face/1.4.0","python/rife","rife-profiles/cuda.json","rife-profiles/cpu.json"})
            Swap("runtime/"+key,Path.Combine(runtime,key),backup);
        Console.WriteLine("Checking Face and RIFE CUDA on this PC...");
        Run(Path.Combine(runtime,"python/motion-align-face/1.4.0/venv/Scripts/python.exe"),"-I -B -c \"import mediapipe as m; m.tasks.vision.FaceLandmarker.create_from_model_path('models/motion-align-face/float16-1/face_landmarker.task').close(); print('Face model loaded')\"",runtime);
        Run(Path.Combine(runtime,"python/rife/venv/Scripts/python.exe"),"-I -B -c \"import torch, torchvision, sys; sys.path.insert(0,'python/rife/source'); import RIFE_HDv3; print(torch.cuda.get_device_name(0)); print(torch.ones(1,device='cuda').item())\"",runtime);
        CheckClosed();
        Console.WriteLine("Installing effects and panel. Previous files go to "+appBackup);
        Swap("plugins",Path.Combine(support,"Plug-ins","Shiftloom"),appBackup);
        Swap("Shiftloom.jsx",Path.Combine(support,"Scripts","ScriptUI Panels","Shiftloom.jsx"),appBackup);
        undo.Clear();
    }
    [STAThread] static int Main(string[] args) {
        Console.Title=Title;
        Console.WriteLine(Title+"\nMotion Align 2   |   Frame Repair   |   RIFE Retimer   |   Shiftloom panel\n");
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
                try { Install(); }
                catch {
                    while(undo.Count>0) {
                        try {undo.Pop()();}
                        catch(Exception ex) {Console.Error.WriteLine("Restore failed: "+ex.Message);}
                    }
                    throw;
                }
            }
            try { Directory.Delete(stage,true); } catch(IOException) { Console.WriteLine("Empty staging folders retained at "+stage); }
            string done="Installation complete. Start After Effects and open Window > Shiftloom.jsx.";
            Console.WriteLine(done);
            return 0;
        } catch(Exception e) {
            Console.Error.WriteLine(e);
            if(!quiet) MessageBox.Show(e.Message+"\n"+stage,Title,MessageBoxButtons.OK,MessageBoxIcon.Error);
            return 1;
        }
    }
}
