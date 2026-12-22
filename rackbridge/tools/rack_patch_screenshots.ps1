# Opens each given patch in VCV Rack with a SANDBOX user folder (never the production one),
# waits until the modules are running, and saves a PNG of Rack's own window (PrintWindow, so other
# windows on top never end up in the picture); then closes Rack.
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
	[int]$Frames = 1,        # >1: a numbered PNG sequence for a GIF
	[int]$IntervalMs = 100,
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
	[DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr h, IntPtr after, int x, int y, int cx, int cy, uint flags);
	[DllImport("user32.dll")] public static extern bool PrintWindow(IntPtr h, IntPtr hdc, uint flags);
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
		# A fixed size for the same framing every time, without forcing the window to the front
		# (SWP_NOACTIVATE | SWP_NOZORDER): someone may be working on this desktop.
		[void][RbRack]::ShowWindow($h, 1)
		[void][RbRack]::SetWindowPos($h, [IntPtr]::Zero, 0, 0, 1936, 1048, 0x0010 -bor 0x0004)
		Start-Sleep -Milliseconds $WaitMs
		$r = New-Object RbRack+RECT
		[void][RbRack]::GetWindowRect($h, [ref]$r)
		$w = $r.Right - $r.Left; $ht = $r.Bottom - $r.Top
		if ($w -le 0 -or $ht -le 0) { Write-Warning "$patch : window has no size"; continue }
		$name = "patch-" + [IO.Path]::GetFileNameWithoutExtension($patch)
		# One picture, or with -Frames N a sequence name-000.png ... every -IntervalMs (for GIFs:
		# tools/frames_to_gif.py). Frames stay in memory until the run ends, so timing stays even.
		$shots = @()
		$t0 = [Diagnostics.Stopwatch]::StartNew()
		for ($k = 0; $k -lt [Math]::Max(1, $Frames); $k++) {
			while ($t0.ElapsedMilliseconds -lt $k * $IntervalMs) { Start-Sleep -Milliseconds 2 }
			$bmp = New-Object System.Drawing.Bitmap $w, $ht
			$g = [System.Drawing.Graphics]::FromImage($bmp)
			# Copy Rack's own window, never the screen: PW_RENDERFULLCONTENT (2) renders the OpenGL
			# content even when other windows cover it.
			$hdc = $g.GetHdc()
			$ok = [RbRack]::PrintWindow($h, $hdc, 2)
			$g.ReleaseHdc($hdc)
			$g.Dispose()
			if (-not $ok) { Write-Warning "$patch : PrintWindow failed"; $bmp.Dispose(); break }
			if ($crop) {
				$c = [int[]]($crop -split ',')
				$cut = $bmp.Clone((New-Object System.Drawing.Rectangle $c[0], $c[1], $c[2], $c[3]), $bmp.PixelFormat)
				$bmp.Dispose(); $bmp = $cut
			}
			$shots += $bmp
		}
		for ($k = 0; $k -lt $shots.Count; $k++) {
			$file = if ($Frames -gt 1) { Join-Path $OutDir ("{0}-{1:D3}.png" -f $name, $k) } else { Join-Path $OutDir "$name.png" }
			$shots[$k].Save($file, [System.Drawing.Imaging.ImageFormat]::Png)
			$shots[$k].Dispose()
		}
		"$name : $($shots.Count) picture(s) ${w}x${ht} in $OutDir"
	} finally {
		if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force }
		Start-Sleep -Milliseconds 800
	}
}
