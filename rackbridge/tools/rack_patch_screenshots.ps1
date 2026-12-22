# Opens each given patch in VCV Rack with a SANDBOX user folder (never the production one),
# waits until the modules are running, and saves a PNG of Rack's window; then closes Rack.
# Used for the manual's recipe pictures (docs/patches/*.vcv -> docs/img/patch-*.png).
#
#   pwsh tools/rack_patch_screenshots.ps1 -UserDir <sandbox> -OutDir <folder> -Patches "a.vcv@x,y,w,h;b.vcv"
#   (@x,y,w,h is an optional crop in window pixels; separate patches with ';')
#
# The sandbox needs the plug-ins the patches use (vcv-lab tools/make-sandbox.sh builds one).
# A patch's SEND / RECV / VOICE really open their buses while Rack runs: mute whatever plays
# those buses in the DAW first.
param(
	[Parameter(Mandatory = $true)][string]$UserDir,
	[Parameter(Mandatory = $true)][string]$OutDir,
	[string]$Rack = "C:\Program Files\VCV\Rack2Pro\Rack.exe",
	[int]$WaitMs = 6000,
	[Parameter(Mandatory = $true, ValueFromRemainingArguments = $true)][string[]]$Patches
)
$ErrorActionPreference = "Stop"

$prod = Join-Path $env:LOCALAPPDATA "Rack2"
if ((Resolve-Path $UserDir).Path.TrimEnd('\') -ieq (Resolve-Path $prod).Path.TrimEnd('\')) {
	throw "refusing: $UserDir is the production Rack user folder"
}

Add-Type -AssemblyName System.Drawing
Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class RbRack {
	[DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
	[DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
	[DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
	[DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
	[StructLayout(LayoutKind.Sequential)] public struct RECT { public int Left, Top, Right, Bottom; }
}
"@
[void][RbRack]::SetProcessDPIAware()
New-Item -ItemType Directory -Force $OutDir | Out-Null

foreach ($item in ($Patches -split ';' | Where-Object { $_ })) {  # -File passes a list as one string
	# "patch.vcv@x,y,w,h" crops the window picture to that rectangle (window pixels).
	$patch, $crop = $item -split '@', 2
	$patchPath = (Resolve-Path $patch).Path
	# Rack is closed by killing it, and Rack reads an unfinished log.txt as a crash and then asks,
	# instead of loading the patch. The sandbox's log is disposable (production was refused above).
	Remove-Item -Force -ErrorAction SilentlyContinue (Join-Path $UserDir "log.txt")
	$p = Start-Process -FilePath $Rack -ArgumentList "-u", "`"$((Resolve-Path $UserDir).Path)`"", "`"$patchPath`"" -PassThru
	try {
		$deadline = (Get-Date).AddSeconds(30)
		do { Start-Sleep -Milliseconds 300; $p.Refresh() } while ($p.MainWindowHandle -eq [IntPtr]::Zero -and (Get-Date) -lt $deadline)
		if ($p.MainWindowHandle -eq [IntPtr]::Zero) { Write-Warning "$patch : no window"; continue }
		$h = $p.MainWindowHandle
		[void][RbRack]::ShowWindow($h, 3)  # maximised: the same framing every time
		[void][RbRack]::SetForegroundWindow($h)
		Start-Sleep -Milliseconds $WaitMs
		$r = New-Object RbRack+RECT
		[void][RbRack]::GetWindowRect($h, [ref]$r)
		$w = $r.Right - $r.Left; $ht = $r.Bottom - $r.Top
		$bmp = New-Object System.Drawing.Bitmap $w, $ht
		$g = [System.Drawing.Graphics]::FromImage($bmp)
		$g.CopyFromScreen($r.Left, $r.Top, 0, 0, $bmp.Size)  # OpenGL: copy what is on screen
		$g.Dispose()
		if ($crop) {
			$c = [int[]]($crop -split ',')
			$cut = $bmp.Clone((New-Object System.Drawing.Rectangle $c[0], $c[1], $c[2], $c[3]), $bmp.PixelFormat)
			$bmp.Dispose(); $bmp = $cut
		}
		$file = Join-Path $OutDir ("patch-" + [IO.Path]::GetFileNameWithoutExtension($patch) + ".png")
		$bmp.Save($file, [System.Drawing.Imaging.ImageFormat]::Png)
		"$file $($bmp.Width)x$($bmp.Height)"
		$bmp.Dispose()
	} finally {
		if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force }
		Start-Sleep -Milliseconds 800
	}
}
