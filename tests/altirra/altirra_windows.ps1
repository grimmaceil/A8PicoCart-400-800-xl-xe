# Lists an Altirra process's visible windows and the text of any dialog (an
# error box would wait for a click). Used by run_altirra.py.
#   altirra_windows.ps1 -ProcessId <pid>
param([int]$ProcessId)
Add-Type @"
using System;
using System.Text;
using System.Runtime.InteropServices;
public class AltWin {
  public delegate bool EnumProc(IntPtr h, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumWindows(EnumProc f, IntPtr l);
  [DllImport("user32.dll")] public static extern bool EnumChildWindows(IntPtr p, EnumProc f, IntPtr l);
  [DllImport("user32.dll")] public static extern int GetWindowText(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern int GetClassName(IntPtr h, StringBuilder s, int n);
  [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint pid);
  [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
}
"@
$out = New-Object System.Collections.ArrayList
[AltWin]::EnumWindows({ param($h, $l)
  $p = 0; [AltWin]::GetWindowThreadProcessId($h, [ref]$p) | Out-Null
  if ($p -eq $ProcessId -and [AltWin]::IsWindowVisible($h)) {
    $t = New-Object System.Text.StringBuilder 512; $c = New-Object System.Text.StringBuilder 256
    [AltWin]::GetWindowText($h, $t, 512) | Out-Null; [AltWin]::GetClassName($h, $c, 256) | Out-Null
    [void]$out.Add("WINDOW [$c] $t")
    if ($c.ToString() -eq '#32770') {
      [AltWin]::EnumChildWindows($h, { param($h2, $l2)
        $t2 = New-Object System.Text.StringBuilder 1024; $c2 = New-Object System.Text.StringBuilder 256
        [AltWin]::GetWindowText($h2, $t2, 1024) | Out-Null; [AltWin]::GetClassName($h2, $c2, 256) | Out-Null
        if ($t2.Length -gt 0 -and $c2.ToString() -eq 'Static') { [void]$out.Add("  TEXT $t2") }
        $true }, [IntPtr]::Zero) | Out-Null
    }
  }
  $true }, [IntPtr]::Zero) | Out-Null
$out
