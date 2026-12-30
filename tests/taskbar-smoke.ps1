param([string]$Executable = "$PSScriptRoot\..\build\Release\TrayWidget.exe",
      [ValidateRange(0,2)][int]$ActionRow = 0,
      [switch]$ChartDraft, [switch]$NetworkFirst, [switch]$Acrylic, [switch]$AcrylicPixels)
$ErrorActionPreference = 'Stop'
if ($AcrylicPixels) { $Acrylic = $true }
Add-Type -TypeDefinition @"
using System;
using System.Runtime.InteropServices;
public static class TrayWidgetProbe {
    [DllImport("user32.dll", CharSet=CharSet.Unicode)]
    public static extern IntPtr FindWindowEx(IntPtr parent, IntPtr after, string name, string title);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr window);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr h, out uint id);
    [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint message, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern IntPtr GetParent(IntPtr window);
    [DllImport("user32.dll")] public static extern IntPtr GetWindow(IntPtr window, uint command);
    [DllImport("user32.dll")] public static extern IntPtr GetForegroundWindow();
    [DllImport("dwmapi.dll")] public static extern int DwmGetWindowAttribute(IntPtr window, int attribute, out int value, int size);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out Rect rect);
    public struct Rect { public int left, top, right, bottom; }
    [DllImport("user32.dll")] public static extern uint GetDpiForWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern IntPtr SetThreadDpiAwarenessContext(IntPtr mode);
    [DllImport("user32.dll")] public static extern IntPtr GetDC(IntPtr window);
    [DllImport("user32.dll")] public static extern int ReleaseDC(IntPtr window, IntPtr dc);
    [DllImport("gdi32.dll")] public static extern uint GetPixel(IntPtr dc, int x, int y);
    public static void DragMessage(IntPtr h, uint message, int x, int y) {
        int dpi = (int)GetDpiForWindow(h);
        int point = ((y*dpi/96)<<16) | (x*dpi/96);
        if (!PostMessageW(h, message, (IntPtr)(message == 0x202 ? 0 : 1), (IntPtr)point)) throw new Exception("Drag message failed");
    }
    public static string Bounds(IntPtr window) {
        Rect rect;
        if (!GetWindowRect(window, out rect)) throw new Exception("Missing window");
        return String.Format("({0}, {1}) {2}x{3}", rect.left, rect.top, rect.right-rect.left, rect.bottom-rect.top);
    }
}
"@
function Find-ProbeWindow([long]$ParentHandle, [string]$ClassName) {
    $title = if ($ClassName -eq "Shell_TrayWnd") { "" } else { "TrayWidget" }
    [TrayWidgetProbe]::FindWindowEx([IntPtr]$ParentHandle, [IntPtr]::Zero, $ClassName, $title)
}
function Assert-ProbeAcrylic([int]$WidthDip, [string]$Stage) {
    $layer = [TrayWidgetProbe]::FindWindowEx(0,0,'TrayWidget.Acrylic','')
    [uint32]$owner = 0
    [void][TrayWidgetProbe]::GetWindowThreadProcessId($layer,[ref]$owner)
    if ($owner -ne $process.Id -or ![TrayWidgetProbe]::IsWindowVisible($layer) -or
        [TrayWidgetProbe]::GetWindow($manager,4) -ne $layer) { throw 'Missing Acrylic owner' }
    if ([TrayWidgetProbe]::GetForegroundWindow() -ne $layer) { throw 'Acrylic lost activation' }
    $material = 0
    if ([TrayWidgetProbe]::DwmGetWindowAttribute($layer,38,[ref]$material,4) -ne 0 -or $material -ne 3) {
        throw 'Expected DWMSBT_TRANSIENTWINDOW'
    }
    $frame = New-Object TrayWidgetProbe+Rect
    $tray = New-Object TrayWidgetProbe+Rect
    [void][TrayWidgetProbe]::GetWindowRect($layer,[ref]$frame)
    [void][TrayWidgetProbe]::GetWindowRect($bar,[ref]$tray)
    $gap = [Math]::Max($tray.top-$frame.bottom,$frame.top-$tray.bottom)
    if ([Math]::Abs($gap-12*$dpi/96) -gt 2 -or
        [Math]::Abs($frame.left-$normal.left-6*$dpi/96) -gt 2 -or
        [Math]::Abs($frame.right-$frame.left-$WidthDip*$dpi/96) -gt 2) { throw 'Acrylic escaped the panel' }
    Write-Host "Acrylic $([TrayWidgetProbe]::Bounds($layer)), gap $gap px"
    if ($AcrylicPixels) {
        # Sample the inset above the cards. A grey fallback still reports
        # DWMSBT_TRANSIENTWINDOW and can disappear on the first resize.
        $y = $frame.top + [Math]::Round(2*$dpi/96)
        $dc = [TrayWidgetProbe]::GetDC(0)
        try {
            $blue = [TrayWidgetProbe]::GetPixel($dc,($frame.left+60*$dpi/96),$y)
            $red = [TrayWidgetProbe]::GetPixel($dc,($frame.left+220*$dpi/96),$y)
        } finally { [void][TrayWidgetProbe]::ReleaseDC(0,$dc) }
        Write-Host ('Pass {0} {1} COLORREF {2:X6} {3:X6}' -f $pass,$Stage,$blue,$red)
        if (($blue -shr 16) -lt ($blue -band 255)+10 -or ($red -band 255) -lt ($red -shr 16)+10) {
            throw "Acrylic did not show the two test colours on pass $pass ($Stage)"
        }
    }
}
function Close-ProbeWindow([IntPtr]$Handle) {
    [uint32]$owner = 0
    [void][TrayWidgetProbe]::GetWindowThreadProcessId($Handle, [ref]$owner)
    if ($owner -ne $process.Id) { throw 'Refusing to close a window outside the test process' }
    if (![TrayWidgetProbe]::PostMessageW($Handle, 16, [IntPtr]::Zero, [IntPtr]::Zero)) { throw 'WM_CLOSE failed' }
}
function Wait-ProbeStrip([IntPtr]$Previous) {
    for ($i=0; $i -lt 50; ++$i) {
        Start-Sleep -Milliseconds 100
        if ($process.HasExited) { throw "Unexpected exit $($process.ExitCode)" }
        $child = Find-ProbeWindow $bar 'TrayWidget.Strip'
        if ($child -ne $Previous -and [TrayWidgetProbe]::IsWindowVisible($child) -and
            [TrayWidgetProbe]::GetParent($child) -eq $bar) {
            Write-Host "Child $child $([TrayWidgetProbe]::Bounds($child))"
            return $child
        }
    }
    throw 'No visible strip under the taskbar'
}
if (Get-Process -Name TrayWidget -ErrorAction SilentlyContinue) { throw 'Exit the existing TrayWidget before running this test' }
$bar = Find-ProbeWindow 0 'Shell_TrayWnd'
if ($bar -eq [IntPtr]::Zero) { throw 'Taskbar missing' }
$process = Start-Process -FilePath $Executable -WindowStyle Hidden -PassThru
$pattern = $null
try {
    $oldContext = [TrayWidgetProbe]::SetThreadDpiAwarenessContext(-4)
    $original = Wait-ProbeStrip 0
    $controller = Find-ProbeWindow 0 'TrayWidget.Controller'
    [uint32]$owner = 0
    [void][TrayWidgetProbe]::GetWindowThreadProcessId($controller, [ref]$owner)
    if ($owner -ne $process.Id) { throw 'Unexpected controller' }
    if ($AcrylicPixels) {
        Add-Type -AssemblyName System.Windows.Forms
        $strip = New-Object TrayWidgetProbe+Rect
        [void][TrayWidgetProbe]::GetWindowRect($original,[ref]$strip)
        $scale = [TrayWidgetProbe]::GetDpiForWindow($bar)/96
        $pattern = New-Object Windows.Forms.Form
        $pattern.FormBorderStyle = 'None'
        $pattern.StartPosition = 'Manual'
        $pattern.ShowInTaskbar = $false
        $pattern.BackColor = [Drawing.Color]::RoyalBlue
        $top = if ($strip.top -gt 0) { $strip.top-420*$scale } else { $strip.bottom }
        $pattern.SetBounds($strip.left,$top,300*$scale,420*$scale)
        $right = New-Object Windows.Forms.Panel
        $right.Dock = 'Right'
        $right.Width = 150*$scale
        $right.BackColor = [Drawing.Color]::OrangeRed
        $pattern.Controls.Add($right)
        $pattern.Show()
        $pattern.Refresh()
    }
    # A child can be visible before Micula arranges the first hit-test tree.
    # Wait for the first sampling interval before posting a synthetic click.
    Start-Sleep -Milliseconds 1200
    foreach ($pass in 1,2) {
        if ($pattern) { [Windows.Forms.Application]::DoEvents() }
        if ($pass -eq 1 -and $NetworkFirst) {
            [TrayWidgetProbe]::DragMessage($original,0x201,30,15)
            [TrayWidgetProbe]::DragMessage($original,0x202,30,15)
        } elseif (![TrayWidgetProbe]::PostMessageW($controller, 0x802a, 0, 0)) { throw 'Open failed' }
        Start-Sleep -Milliseconds 650
        $manager = [TrayWidgetProbe]::FindWindowEx(0,0,'TrayWidget.Manager','')
        [void][TrayWidgetProbe]::GetWindowThreadProcessId($manager, [ref]$owner)
        if ($owner -ne $process.Id -or ![TrayWidgetProbe]::IsWindowVisible($manager) -or
            ![TrayWidgetProbe]::IsWindowVisible($original)) { throw 'Panel did not coexist with the strip' }
        $normal = New-Object TrayWidgetProbe+Rect
        [void][TrayWidgetProbe]::GetWindowRect($manager,[ref]$normal)
        $dpi = [TrayWidgetProbe]::GetDpiForWindow($manager)
        $normalWidth = [Math]::Round(($normal.right-$normal.left)*96/$dpi)-12
        if ($Acrylic) { Assert-ProbeAcrylic $normalWidth 'open' }
        $editX = [Math]::Round(($normal.right-$normal.left)*96/$dpi)-21
        $editY = 23 + 54*$ActionRow
        if ($pass -eq 2) {
            [TrayWidgetProbe]::DragMessage($manager,0x201,$editX,($editY+26))
            [TrayWidgetProbe]::DragMessage($manager,0x202,$editX,($editY+26))
            # Allow the 300 ms PageHost slide and final HWND resize to settle.
            Start-Sleep -Milliseconds 450
            $settings = New-Object TrayWidgetProbe+Rect
            [void][TrayWidgetProbe]::GetWindowRect($manager,[ref]$settings)
            if ([Math]::Abs($settings.right-$settings.left-256*$dpi/96) -gt 2 -or
                ![TrayWidgetProbe]::IsWindowVisible($original)) { throw 'Settings did not open' }
            if ($Acrylic) { Assert-ProbeAcrylic 244 'settings' }
            [TrayWidgetProbe]::DragMessage($manager,0x201,235,23)
            [TrayWidgetProbe]::DragMessage($manager,0x202,235,23)
            Start-Sleep -Milliseconds 450
            [void][TrayWidgetProbe]::GetWindowRect($manager,[ref]$settings)
            if ($settings.left -ne $normal.left -or $settings.right -ne $normal.right -or
                $settings.top -ne $normal.top -or $settings.bottom -ne $normal.bottom) {
                throw 'Settings return did not restore the original panel bounds'
            }
            if ($Acrylic) { Assert-ProbeAcrylic $normalWidth 'back' }
        }
        [TrayWidgetProbe]::DragMessage($manager,0x201,$editX,$editY)
        [TrayWidgetProbe]::DragMessage($manager,0x202,$editX,$editY)
        Start-Sleep -Milliseconds 400
        if ([TrayWidgetProbe]::IsWindowVisible($original)) { throw 'Failed to enter edit mode' }
        Write-Host "Manager $manager $([TrayWidgetProbe]::Bounds($manager))"
        if ($Acrylic) { Assert-ProbeAcrylic 434 'editing' }
        $keyboard = if ($Acrylic) { [TrayWidgetProbe]::GetWindow($manager,4) } else { $manager }
        $popup = New-Object TrayWidgetProbe+Rect
        $taskbar = New-Object TrayWidgetProbe+Rect
        [void][TrayWidgetProbe]::GetWindowRect($manager,[ref]$popup)
        [void][TrayWidgetProbe]::GetWindowRect($bar,[ref]$taskbar)
        if ([Math]::Abs($popup.bottom-$taskbar.bottom) -gt 2 -and
            [Math]::Abs($popup.top-$taskbar.top) -gt 2) { throw 'Targets misaligned with taskbar' }
        $slotY = [Math]::Round((($taskbar.top+$taskbar.bottom)/2-$popup.top)*96/$dpi)
        if (($Acrylic -or $ChartDraft) -and $pass -eq 2) {
            # Create a two-source draft and leave the user's saved layout alone.
            $panelLayer = [TrayWidgetProbe]::GetWindow($manager,4)
            if (!$panelLayer -or ![TrayWidgetProbe]::IsWindowVisible($panelLayer)) { throw 'Missing material window for chart bounds' }
            $frame = New-Object TrayWidgetProbe+Rect
            [void][TrayWidgetProbe]::GetWindowRect($panelLayer,[ref]$frame)
            $actionY = [Math]::Round(($frame.bottom-$popup.top)*96/$dpi)-20
            [TrayWidgetProbe]::DragMessage($manager,0x201,225,$actionY)
            [TrayWidgetProbe]::DragMessage($manager,0x202,225,$actionY)
            Start-Sleep -Milliseconds 350
            [void][TrayWidgetProbe]::GetWindowRect($panelLayer,[ref]$frame)
            if ([Math]::Abs(($frame.bottom-$frame.top)*96/$dpi-344) -gt 2) { throw 'Card designer did not open' }
            if ($Acrylic) { Assert-ProbeAcrylic 434 'custom card' }
            Write-Host "Chart designer $([TrayWidgetProbe]::Bounds($panelLayer))"
            $formY = [Math]::Round(($frame.top-$popup.top)*96/$dpi)+4
            # Memory area chart, dual mode, paging-file bars, overlay, add to draft.
            foreach ($point in @(@(328,152),@(275,112),@(380,24),@(110,188),@(380,112),@(395,72),@(390,320))) {
                [TrayWidgetProbe]::DragMessage($manager,0x201,$point[0],($formY+$point[1]))
                [TrayWidgetProbe]::DragMessage($manager,0x202,$point[0],($formY+$point[1]))
                Start-Sleep -Milliseconds 80
            }
            Start-Sleep -Milliseconds 320
            [void][TrayWidgetProbe]::GetWindowRect($panelLayer,[ref]$frame)
            if ([Math]::Abs(($frame.bottom-$frame.top)*96/$dpi-344) -lt 2) { throw 'Designer did not return to editing' }
        }
        if ($pass -eq 1) {
            [TrayWidgetProbe]::DragMessage($manager,0x201,60,$slotY)
            Start-Sleep -Milliseconds 50
            [TrayWidgetProbe]::DragMessage($manager,0x200,120,($slotY-28))
            [TrayWidgetProbe]::DragMessage($manager,0x200,310,$slotY)
            Start-Sleep -Milliseconds 300
            $ghost = [TrayWidgetProbe]::FindWindowEx(0,0,'MiculaDesktopOverlay','')
            [void][TrayWidgetProbe]::GetWindowThreadProcessId($ghost,[ref]$owner)
            if ($owner -ne $process.Id -or ![TrayWidgetProbe]::IsWindowVisible($ghost)) { throw 'Missing live preview' }
            # The same grab point must move by exactly the pointer delta within one slot.
            $first = New-Object TrayWidgetProbe+Rect
            $second = New-Object TrayWidgetProbe+Rect
            [void][TrayWidgetProbe]::GetWindowRect($ghost,[ref]$first)
            [TrayWidgetProbe]::DragMessage($manager,0x200,342,$slotY)
            Start-Sleep -Milliseconds 200
            [void][TrayWidgetProbe]::GetWindowRect($ghost,[ref]$second)
            if ([Math]::Abs($second.left-$first.left-32*$dpi/96) -gt 2 -or $first.top -ne $second.top) {
                throw 'Drag preview drifted away from the grab point'
            }
            Write-Host "Drag preview $([TrayWidgetProbe]::Bounds($ghost)), DPI $dpi"
            [void][TrayWidgetProbe]::PostMessageW($keyboard,0x100,27,0)
            Start-Sleep -Milliseconds 200
            if (![TrayWidgetProbe]::IsWindowVisible($manager)) { throw 'Escape missed active drag' }
        } elseif ($NetworkFirst) {
            # Drop into the panel, then discard the new draft without saving it.
            $cardY = if ($popup.top -lt $taskbar.top) { 140 } else { 2*$slotY+40 }
            if ($Acrylic) {
                $frame = New-Object TrayWidgetProbe+Rect
                [void][TrayWidgetProbe]::GetWindowRect($keyboard,[ref]$frame)
                $cardY = [Math]::Round(($frame.top-$popup.top)*96/$dpi)+28
            }
            [TrayWidgetProbe]::DragMessage($manager,0x201,60,$slotY)
            [TrayWidgetProbe]::DragMessage($manager,0x200,100,$cardY)
            Start-Sleep -Milliseconds 150
            [TrayWidgetProbe]::DragMessage($manager,0x202,100,$cardY)
            $positions = @()
            for ($i=0; $i -lt 24; $i++) {
                Start-Sleep -Milliseconds 15
                $layer = [TrayWidgetProbe]::FindWindowEx(0,0,'MiculaDesktopOverlay','')
                $bounds = New-Object TrayWidgetProbe+Rect
                [void][TrayWidgetProbe]::GetWindowThreadProcessId($layer,[ref]$owner)
                if ($owner -eq $process.Id -and [TrayWidgetProbe]::IsWindowVisible($layer) -and
                    [TrayWidgetProbe]::GetWindowRect($layer,[ref]$bounds)) { $positions += $bounds.left }
            }
            Write-Host "Release animation X positions (px): $positions"
            if ([TrayWidgetProbe]::IsWindowVisible($layer) -and $owner -eq $process.Id) { throw 'Preview outlived animation' }
        }
        if ($pass -eq 1 -or $NetworkFirst) {
            [void][TrayWidgetProbe]::PostMessageW($keyboard,0x100,27,0)
            Start-Sleep -Milliseconds 300
            if (![TrayWidgetProbe]::IsWindowVisible($manager) -or ![TrayWidgetProbe]::IsWindowVisible($original)) {
                throw 'Escape did not return to the interactive panel'
            }
            [void][TrayWidgetProbe]::GetWindowRect($manager,[ref]$popup)
            if ($popup.left -ne $normal.left -or $popup.bottom -ne $normal.bottom -or
                $popup.top -ne $normal.top -or $popup.right -ne $normal.right) { throw 'Panel bounds changed' }
            if ($Acrylic) { Assert-ProbeAcrylic $normalWidth 'cancel' }
        }
        Close-ProbeWindow $manager
        Start-Sleep -Milliseconds 350
        if ($Acrylic -and [TrayWidgetProbe]::IsWindowVisible(
            [TrayWidgetProbe]::FindWindowEx(0,0,'TrayWidget.Acrylic',''))) { throw 'Acrylic outlived panel' }
        if ([TrayWidgetProbe]::IsWindowVisible($manager) -or ![TrayWidgetProbe]::IsWindowVisible($original)) {
            throw 'Strip did not return after dismissal'
        }
    }
    Close-ProbeWindow $original
    $recreated = Wait-ProbeStrip $original
    Start-Sleep -Milliseconds 1300
} finally {
    if ($pattern) { $pattern.Dispose() }
    [void][TrayWidgetProbe]::SetThreadDpiAwarenessContext($oldContext)
    if (!$process.HasExited) {
        $controller = Find-ProbeWindow 0 'TrayWidget.Controller'
        if ($controller -ne [IntPtr]::Zero) { Close-ProbeWindow $controller }
    }
    if (!$process.WaitForExit(8000)) { throw 'Test process did not exit' }
    if ($process.ExitCode -ne 0) { throw "Exit code $($process.ExitCode)" }
}
Write-Host 'Taskbar attach, manager, drag cancellation, recovery and shutdown passed.'
