# Saves a picture of an Altirra process's main window. run_altirra.py starts
# Altirra minimised, so the window is first restored far off screen, without
# being activated, and drawn with PrintWindow.
#   altirra_shot.ps1 -ProcessId <pid> -Out <file.png>
param([int]$ProcessId, [string]$Out)
Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public class AltShot {
  [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
  [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
  [StructLayout(LayoutKind.Sequential)] public struct WINDOWPLACEMENT {
    public int length, flags, showCmd; public POINT min, max; public RECT normal; }
  [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
  [DllImport("user32.dll")] public static extern bool GetWindowPlacement(IntPtr h, ref WINDOWPLACEMENT p);
  [DllImport("user32.dll")] public static extern bool SetWindowPlacement(IntPtr h, ref WINDOWPLACEMENT p);
  [DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
  [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
}
"@
[AltShot]::SetProcessDPIAware() | Out-Null
$p = Get-Process -Id $ProcessId -ErrorAction SilentlyContinue
if (-not $p -or $p.MainWindowHandle -eq 0) { "no Altirra window"; exit 1 }
$h = $p.MainWindowHandle
$wp = New-Object AltShot+WINDOWPLACEMENT
$wp.length = [System.Runtime.InteropServices.Marshal]::SizeOf($wp)
[AltShot]::GetWindowPlacement($h, [ref]$wp) | Out-Null
$w = $wp.normal.R - $wp.normal.L; $ht = $wp.normal.B - $wp.normal.T
$wp.normal.L = -20000; $wp.normal.T = -20000; $wp.normal.R = -20000 + $w; $wp.normal.B = -20000 + $ht
$wp.showCmd = 4		# SW_SHOWNOACTIVATE
[AltShot]::SetWindowPlacement($h, [ref]$wp) | Out-Null
Start-Sleep -Milliseconds 700
$r = New-Object AltShot+RECT
[AltShot]::GetWindowRect($h, [ref]$r) | Out-Null
$w = $r.R - $r.L; $ht = $r.B - $r.T
$bmp = New-Object System.Drawing.Bitmap $w, $ht
$g = [System.Drawing.Graphics]::FromImage($bmp)
$hdc = $g.GetHdc()
[AltShot]::PrintWindow($h, $hdc, 2) | Out-Null
$g.ReleaseHdc($hdc)
$bmp.Save($Out)
"$w x $ht -> $Out"
