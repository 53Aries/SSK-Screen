# Drives dist\ssk-screen.exe with the pretend printer and pretend Wi-Fi, by messages to its own window only. Saves two pictures.
Set-Location (Split-Path $PSScriptRoot)
Add-Type -ReferencedAssemblies System.Drawing @'
using System; using System.Drawing; using System.Runtime.InteropServices;
public static class Win {
  [DllImport("user32.dll")] public static extern IntPtr PostMessage(IntPtr h, uint m, IntPtr w, IntPtr l);
  [DllImport("user32.dll")] static extern bool PrintWindow(IntPtr h, IntPtr dc, uint f);
  [DllImport("user32.dll")] static extern bool SetProcessDPIAware();
  public static void Tap(IntPtr h, int x, int y) { IntPtr p = (IntPtr)(y << 16 | x); PostMessage(h, 0x201, (IntPtr)1, p); System.Threading.Thread.Sleep(80); PostMessage(h, 0x202, IntPtr.Zero, p); System.Threading.Thread.Sleep(350); }
  public static void Shot(IntPtr h, string file) { SetProcessDPIAware(); using (var b = new Bitmap(816, 519)) { using (var g = Graphics.FromImage(b)) { var dc = g.GetHdc(); PrintWindow(h, dc, 2); g.ReleaseHdc(dc); } b.Save(file); } }
}
'@
$env:SSK_NMCLI = "$env:TEMP\ssk-screen-nmcli-test.json"; Remove-Item $env:SSK_NMCLI -ErrorAction SilentlyContinue
$i = New-Object Diagnostics.ProcessStartInfo("$PWD\.venv\Scripts\python.exe", "-m sim --port 7198 --speed 4")
$i.WorkingDirectory = "$PWD\tools"; $i.UseShellExecute = $false; $i.RedirectStandardInput = $true; $i.CreateNoWindow = $true
$s = [Diagnostics.Process]::Start($i); Start-Sleep 2
$w = Start-Process dist\ssk-screen.exe -PassThru -ArgumentList '-c ssk-screen.conf -m 127.0.0.1:7198 --nmcli ".venv\Scripts\python.exe|tools\sim\nmcli.py"'
Start-Sleep 3; $w.Refresh(); $h = $w.MainWindowHandle
[Win]::Tap($h, 700, 378); Start-Sleep 5              # Wi-Fi
[Win]::Tap($h, 300, 215); Start-Sleep 5              # Guest, an open network
[Win]::Shot($h, "$PWD\tests\out\win-wifi.png")
[Win]::Tap($h, 155, 36); [Win]::Tap($h, 350, 378); Start-Sleep 1   # Back, Print a file
[Win]::Tap($h, 300, 340); Start-Sleep 1; [Win]::Tap($h, 560, 285); Start-Sleep 3   # Benchy, Print
[Win]::Shot($h, "$PWD\tests\out\win-print.png")
$w.Refresh(); "memory {0:n1} MB, cpu {1:n2} s, still running: {2}" -f ($w.PrivateMemorySize64 / 1MB), $w.TotalProcessorTime.TotalSeconds, (-not $w.HasExited)
[void]$w.CloseMainWindow(); [void]$w.WaitForExit(3000); $s.Kill(); Remove-Item $env:SSK_NMCLI -ErrorAction SilentlyContinue
