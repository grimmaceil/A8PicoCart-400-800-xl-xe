# survey.py: contact sheets of each disk's trap and plain-drive screenshots,
# side by side, cropped to Altirra's display (with or without the
# debugger's panes). 8 disks per sheet, written next to the screenshots.
#   shotsheet.ps1 -Dir <survey output folder>
param([string]$Dir)
Add-Type -AssemblyName System.Drawing
function Get-Display([System.Drawing.Bitmap]$b, [bool]$debugger) {
	# Altirra's window: title bar and menu ~7% of the height; with the
	# debugger open the display takes ~74% of the width and ~68% of the height
	$x0 = [int]($b.Width * 0.006); $y0 = [int]($b.Height * 0.071)
	if ($debugger) { $x1 = [int]($b.Width * 0.744); $y1 = [int]($b.Height * 0.755) }
	else { $x1 = [int]($b.Width * 0.994); $y1 = [int]($b.Height * 0.99) }
	return New-Object System.Drawing.Rectangle $x0, $y0, ($x1 - $x0), ($y1 - $y0)
}
function Test-Debugger([System.Drawing.Bitmap]$b) {
	# the debugger's Registers pane (white) sits right of the display
	$c = $b.GetPixel([int]($b.Width * 0.87), [int]($b.Height * 0.3))
	return ($c.R -gt 235 -and $c.G -gt 235 -and $c.B -gt 235)
}
$tags = Get-ChildItem -LiteralPath $Dir -Filter '*_trap.png' | Sort-Object Name | ForEach-Object { $_.Name -replace '_trap\.png$', '' }
$w = 400; $h = 260; $label = 22; $perSheet = 8
$font = New-Object System.Drawing.Font 'Consolas', 11
for ($s = 0; $s * $perSheet -lt $tags.Count; $s++) {
	$chunk = $tags[($s * $perSheet)..([math]::Min($tags.Count, ($s + 1) * $perSheet) - 1)]
	$sheet = New-Object System.Drawing.Bitmap (2 * $w + 10), ($chunk.Count * ($h + $label))
	$g = [System.Drawing.Graphics]::FromImage($sheet)
	$g.Clear([System.Drawing.Color]::White)
	$row = 0
	foreach ($tag in $chunk) {
		$y = $row * ($h + $label)
		$g.DrawString("$tag   (left: through the trap, right: plain drive)", $font, [System.Drawing.Brushes]::Black, 2, $y + 2)
		$col = 0
		foreach ($kind in 'trap', 'plain') {
			$p = Join-Path $Dir ($tag + '_' + $kind + '.png')
			if (Test-Path -LiteralPath $p) {
				$b = [System.Drawing.Bitmap]::FromFile($p)
				$g.DrawImage($b, (New-Object System.Drawing.Rectangle ($col * ($w + 10)), ($y + $label), $w, $h), (Get-Display $b (Test-Debugger $b)), [System.Drawing.GraphicsUnit]::Pixel)
				$b.Dispose()
			}
			$col++
		}
		$row++
	}
	$g.Dispose()
	$out = Join-Path $Dir ('sheet{0}.png' -f ($s + 1))
	$sheet.Save($out, [System.Drawing.Imaging.ImageFormat]::Png)
	$sheet.Dispose()
	$out
}
