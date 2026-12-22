# Opens each rackbridge plug-in's editor in the VST3 SDK's editorhost and saves a PNG of
# the editor window, so a change to vst3/source/rbvst_editor.cpp can be looked at without
# a DAW. Nothing is installed: the bundle is loaded from the build tree.
#
#   pwsh tools/editor_screenshots.ps1 -OutDir <folder> [-Bundle build/vst3/VST3/Release/rackbridge.vst3]
#
# Needs build/vst3/bin/editorhost.exe (cmake --build build/vst3 --target editorhost) and
# MSYS2's mingw64/bin on PATH for its runtime DLLs.
param(
	[Parameter(Mandatory = $true)][string]$OutDir,
	[string]$Bundle = "build/vst3/VST3/Release/rackbridge.vst3",
	[int]$WaitMs = 2500
)
$ErrorActionPreference = "Stop"

Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class RbWin {
	[DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
	[DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr dc, uint flags);
	[DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
	[StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
}
"@
[void][RbWin]::SetProcessDPIAware()

$classes = [ordered]@{
	"receive" = "AB416DD7D4D5411CB8027C91D02B5B45"
	"send"    = "C713260246524D69A0202BCF1FDB9302"
	"io"      = "DB5C895935BC4D01AA26DA01AF5A6E6E"
	"midi"    = "EF03ACCE90814BF58F5BFD4D15A1834A"
}
$hostExe = Resolve-Path "build/vst3/bin/editorhost.exe"
$bundlePath = Resolve-Path $Bundle
New-Item -ItemType Directory -Force $OutDir | Out-Null

foreach ($name in $classes.Keys) {
	$p = Start-Process -FilePath $hostExe -ArgumentList "--uid", $classes[$name], "`"$bundlePath`"" -PassThru
	try {
		$deadline = (Get-Date).AddMilliseconds($WaitMs * 4)
		do {
			Start-Sleep -Milliseconds 200
			$p.Refresh()
		} while ($p.MainWindowHandle -eq [IntPtr]::Zero -and (Get-Date) -lt $deadline)
		if ($p.MainWindowHandle -eq [IntPtr]::Zero) { Write-Warning "$name : no window"; continue }
		Start-Sleep -Milliseconds $WaitMs  # let the editor's 100 ms timer fill in the values
		$h = $p.MainWindowHandle
		$r = New-Object RbWin+RECT
		[void][RbWin]::GetWindowRect($h, [ref]$r)
		$w = $r.Right - $r.Left; $ht = $r.Bottom - $r.Top
		$bmp = New-Object System.Drawing.Bitmap $w, $ht
		$g = [System.Drawing.Graphics]::FromImage($bmp)
		$dc = $g.GetHdc()
		[void][RbWin]::PrintWindow($h, $dc, 2)  # PW_RENDERFULLCONTENT
		$g.ReleaseHdc($dc); $g.Dispose()
		$file = Join-Path $OutDir "rackbridge-$name.png"
		$bmp.Save($file, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
		"$file ${w}x$ht"
	} finally {
		if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force }
	}
}
