# survey.py: scores how different each <tag>_trap.png is from <tag>_plain.png.
# Both are shrunk to a 40x24 grid of average colours over the Atari screen
# area (the window's inner region); the score is the mean absolute
# difference per channel, 0-255. Also flags a near-uniform trap screen.
param([string]$Dir)
Add-Type -AssemblyName System.Drawing
function Get-Grid([string]$path) {
	$b = [System.Drawing.Bitmap]::FromFile($path)
	# the emulator's display area: skip the title bar and menu (~100px) and
	# borders; take the middle 80% of the width
	$x0 = [int]($b.Width * 0.1); $x1 = [int]($b.Width * 0.9)
	$y0 = [int]($b.Height * 0.12); $y1 = [int]($b.Height * 0.95)
	$g = New-Object 'double[]' (40 * 24 * 3)
	for ($gy = 0; $gy -lt 24; $gy++) { for ($gx = 0; $gx -lt 40; $gx++) {
		$sx = $x0 + [int](($x1 - $x0) * ($gx + 0.5) / 40); $sy = $y0 + [int](($y1 - $y0) * ($gy + 0.5) / 24)
		$r = 0; $gg = 0; $bb = 0
		foreach ($dx in -3, 0, 3) { foreach ($dy in -3, 0, 3) { $c = $b.GetPixel($sx + $dx, $sy + $dy); $r += $c.R; $gg += $c.G; $bb += $c.B } }
		$i = ($gy * 40 + $gx) * 3; $g[$i] = $r / 9; $g[$i + 1] = $gg / 9; $g[$i + 2] = $bb / 9
	} }
	$b.Dispose()
	return ,$g
}
Get-ChildItem -LiteralPath $Dir -Filter '*_trap.png' | Sort-Object Name | ForEach-Object {
	$tag = $_.Name -replace '_trap\.png$', ''
	$plain = Join-Path $Dir ($tag + '_plain.png')
	if (-not (Test-Path -LiteralPath $plain)) { "{0,-28} no plain screenshot" -f $tag; return }
	$a = Get-Grid $_.FullName; $p = Get-Grid $plain
	$sum = 0.0; for ($i = 0; $i -lt $a.Length; $i++) { $sum += [math]::Abs($a[$i] - $p[$i]) }
	$mean = $sum / $a.Length
	$m = ($a | Measure-Object -Average).Average
	$var = 0.0; foreach ($v in $a) { $var += ($v - $m) * ($v - $m) }; $sd = [math]::Sqrt($var / $a.Length)
	"{0,-28} diff {1,6:N1}   trap screen spread {2,6:N1}{3}" -f $tag, $mean, $sd, $(if ($sd -lt 3) { '  (nearly blank)' } else { '' })
}
