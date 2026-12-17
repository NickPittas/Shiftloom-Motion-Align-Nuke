using System;
using System.ComponentModel;
using System.Drawing;
using System.IO;
using System.Windows.Forms;

internal sealed class Wizard : Form {
    readonly Label heading = new Label(), detail = new Label(), target = new Label();
    readonly Button next = new Button(), close = new Button(), logs = new Button();
    readonly ProgressBar bar = new ProgressBar();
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
        ClientSize = new Size(600,380);
        var banner = new Panel { BackColor=Color.FromArgb(22,31,37), Dock=DockStyle.Top, Height=76 };
        banner.Controls.Add(new Label {Text="Shiftloom",Font=new Font("Segoe UI",18,FontStyle.Bold),
            ForeColor=Color.FromArgb(80,220,202),Location=new Point(24,16),AutoSize=true});
        banner.Controls.Add(new Label {Text="After Effects "+version,ForeColor=Color.White,
            Location=new Point(396,27),Width=178,TextAlign=ContentAlignment.MiddleRight});
        Controls.Add(banner);
        heading.SetBounds(26,94,550,34);
        heading.Font=new Font("Segoe UI",14,FontStyle.Bold);
        heading.Text=check?"Check your installation":"Ready to install";
        target.SetBounds(28,134,548,42);
        target.Text=folder;
        detail.SetBounds(28,181,545,96);
        detail.Text=check?"Check effects, the extension, FFmpeg and the bundled AI runtime.":
            "Motion Align 2, Frame Repair, Shiftloom Retimer and the Shiftloom extension\n\nClose After Effects first. Setup includes FFmpeg and downloads up to 3.1 GB of AI tools. Allow 15 GB of free space.";
        bar.SetBounds(28,281,544,9);
        bar.Visible=false;
        next.SetBounds(332,320,118,35);
        next.Text=check?"Check":"Install";
        next.BackColor=Color.FromArgb(80,220,202);
        next.FlatStyle=FlatStyle.Flat;
        next.FlatAppearance.BorderSize=0;
        close.SetBounds(460,320,112,35);
        close.Text="Cancel";
        logs.SetBounds(28,320,125,35);
        logs.Text="Open log";
        logs.Click+=delegate { try { System.Diagnostics.Process.Start("notepad.exe","\""+logPath+"\""); }
            catch(Exception) {MessageBox.Show(this,logPath,"Setup log");} };
        close.Click+=delegate {Close();};
        Controls.AddRange(new Control[]{heading,target,detail,bar,next,close,logs});
        AcceptButton=next;
        CancelButton=close;
        worker.DoWork+=delegate {run();};
        worker.RunWorkerCompleted+=delegate(object sender,RunWorkerCompletedEventArgs e) {
            result=e.Error==null?0:1;
            bar.Style=ProgressBarStyle.Blocks;
            bar.Value=result==0?100:0;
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
            bar.Visible=true;
            bar.Style=ProgressBarStyle.Marquee;
            close.Enabled=next.Enabled=false;
            next.Text="Working…";
            worker.RunWorkerAsync();
        };
        FormClosing+=delegate(object sender,FormClosingEventArgs e){if(worker.IsBusy)e.Cancel=true;};
    }
    internal void UpdateStep(string text,int percent) {
        BeginInvoke((Action)delegate {
            detail.Text=text;
            bar.Style=percent<0?ProgressBarStyle.Marquee:ProgressBarStyle.Blocks;
            if(percent>=0)bar.Value=Math.Min(100,percent);
        });
    }
    internal int RunWizard() { Application.Run(this); return result; }
}
