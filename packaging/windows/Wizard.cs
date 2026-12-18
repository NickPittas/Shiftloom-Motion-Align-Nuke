using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Drawing;
using System.IO;
using System.Windows.Forms;

internal sealed class Wizard : Form {
    readonly Label heading = new Label(), detail = new Label(), target = new Label(), pct = new Label();
    readonly Button next = new Button(), close = new Button(), logs = new Button();
    readonly ProgressBar bar = new ProgressBar();
    readonly TextBox logBox = new TextBox();
    readonly List<string> pendingLines = new List<string>();
    readonly object pendingLock = new object();
    string pendingStep;
    int pendingPercent;
    readonly System.Windows.Forms.Timer logTimer = new System.Windows.Forms.Timer();
    readonly BackgroundWorker worker = new BackgroundWorker();
    readonly string logPath;
    readonly bool check;
    bool started;
    int result = 2;

    internal Wizard(bool checkOnly, string version, string folder, string log, Action run) {
        logPath = log;
        check = checkOnly;
        Text = "Shiftloom for After Effects";
        Font = new Font("Segoe UI", 10);
        AutoScaleMode = AutoScaleMode.Font;
        StartPosition = FormStartPosition.CenterScreen;
        FormBorderStyle = FormBorderStyle.FixedDialog;
        MaximizeBox = false;
        BackColor = Color.White;
        ClientSize = new Size(720,620);
        var banner = new Panel { BackColor=Color.FromArgb(22,31,37), Dock=DockStyle.Top, Height=76 };
        banner.Controls.Add(new Label {Text="Shiftloom",Font=new Font("Segoe UI",18,FontStyle.Bold),
            ForeColor=Color.FromArgb(80,220,202),Location=new Point(24,16),AutoSize=true});
        banner.Controls.Add(new Label {Text="After Effects "+version,ForeColor=Color.White,
            Location=new Point(516,27),Width=178,TextAlign=ContentAlignment.MiddleRight});
        Controls.Add(banner);
        heading.SetBounds(26,94,668,34);
        heading.Font=new Font("Segoe UI",14,FontStyle.Bold);
        heading.Text=check?"Check your installation":"Ready to install";
        target.SetBounds(28,134,664,42);
        target.Text=folder;
        detail.SetBounds(28,181,664,80);
        detail.Text=check?"Check effects, the extension, FFmpeg and the bundled AI runtime.":
            "Motion Align 2, Frame Repair, Shiftloom Retimer and the Shiftloom extension\n\nClose After Effects first. Setup includes FFmpeg and downloads up to 8 GB of AI tools. Allow 25 GB of free space.";
        bar.Style=ProgressBarStyle.Blocks;
        bar.Minimum=0;
        bar.Maximum=100;
        bar.SetBounds(28,276,600,18);
        bar.Visible=false;
        pct.SetBounds(636,272,56,26);
        pct.Font=new Font("Segoe UI",10,FontStyle.Bold);
        pct.TextAlign=ContentAlignment.MiddleRight;
        pct.Text="0%";
        pct.Visible=false;
        logBox.Multiline=true;
        logBox.ReadOnly=true;
        logBox.WordWrap=true;
        logBox.ScrollBars=ScrollBars.Vertical;
        logBox.Font=new Font("Consolas",9);
        logBox.BackColor=Color.FromArgb(22,31,37);
        logBox.ForeColor=Color.FromArgb(205,214,219);
        logBox.MaxLength=0;
        logBox.TabStop=false;
        logBox.SetBounds(28,308,664,230);
        next.SetBounds(452,560,118,35);
        next.Text=check?"Check":"Install";
        next.BackColor=Color.FromArgb(80,220,202);
        next.FlatStyle=FlatStyle.Flat;
        next.FlatAppearance.BorderSize=0;
        close.SetBounds(580,560,112,35);
        close.Text="Cancel";
        logs.SetBounds(28,560,125,35);
        logs.Text="Open log";
        logs.Click+=delegate { try { System.Diagnostics.Process.Start("notepad.exe","\""+logPath+"\""); }
            catch(Exception) {MessageBox.Show(this,logPath,"Setup log");} };
        close.Click+=delegate {Close();};
        Controls.AddRange(new Control[]{heading,target,detail,bar,pct,logBox,next,close,logs});
        AcceptButton=next;
        CancelButton=close;
        logTimer.Interval=100;
        logTimer.Tick+=delegate {Flush();};
        logTimer.Start();
        worker.DoWork+=delegate {run();};
        worker.RunWorkerCompleted+=delegate(object sender,RunWorkerCompletedEventArgs e) {
            result=e.Error==null?0:1;
            Flush();
            if(result==0) {
                bar.Value=100;
                pct.Text="100%";
            }
            heading.Text=result==0?(check?"Checks passed":"Installation complete"):(check?"Check failed":"Installation failed");
            detail.Text=result==0?"Effects, extension and FFmpeg verified. Bundled Python and the Face model loaded. RIFE CUDA interpolated a frame.\n\nOpen Window → Extensions → Shiftloom in AE, or use Effect Controls directly.":e.Error.Message;
            detail.ForeColor=result==0?Color.DarkGreen:Color.Firebrick;
            next.Visible=false;
            close.Enabled=true;
            close.Text="Finish";
            AcceptButton=close;
            close.Focus();
        };
        next.Click+=delegate {
            if(started)return;
            started=true;
            heading.Text=check?"Checking Shiftloom":"Installing Shiftloom";
            bar.Value=0;
            pct.Text="0%";
            bar.Visible=true;
            pct.Visible=true;
            close.Enabled=next.Enabled=false;
            next.Text="Working…";
            worker.RunWorkerAsync();
        };
        FormClosing+=delegate(object sender,FormClosingEventArgs e){if(worker.IsBusy)e.Cancel=true;};
    }
    // Safe from any thread, and works before the window exists: lines wait in a list
    // until the timer moves them into the log box on the UI thread.
    internal void AddLog(string text) {
        string line=(text??"").Replace("\r\n","\n").Replace("\n",Environment.NewLine);
        lock(pendingLock) pendingLines.Add(line);
    }
    void Flush() {
        string chunk=null, text;
        int percent;
        lock(pendingLock) {
            text=pendingStep;
            percent=pendingPercent;
            pendingStep=null;
            if(pendingLines.Count>0) {
                chunk=String.Join(Environment.NewLine,pendingLines.ToArray())+Environment.NewLine;
                pendingLines.Clear();
            }
        }
        if(chunk!=null) logBox.AppendText(chunk);
        if(text==null) return;
        detail.Text=text;
        int value=Math.Max(bar.Value,Math.Min(100,percent));
        bar.Value=value;
        pct.Text=value+"%";
    }
    // Keeps only the latest step; the timer shows it, so fast steps cannot flood the window.
    internal void UpdateStep(string text,int percent) {
        lock(pendingLock) { pendingStep=text; pendingPercent=Math.Max(pendingPercent,percent); }
    }
    protected override void Dispose(bool disposing) {
        if(disposing) logTimer.Dispose();
        base.Dispose(disposing);
    }
    internal int RunWizard() { Application.Run(this); return result; }
}
