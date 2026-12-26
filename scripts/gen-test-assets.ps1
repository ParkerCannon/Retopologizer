#requires -version 5
<#
  Generates a small procedural test corpus of Wavefront OBJ meshes under
  tests/assets/corpus. Deterministic, no network, no dependencies.

  Shapes: cube, uv_sphere, torus, cylinder, cone, open plane.
#>
$ErrorActionPreference = 'Stop'

$Inv = [System.Globalization.CultureInfo]::InvariantCulture
function F([double]$x) { return $x.ToString('0.########', $Inv) }

$OutDir = Join-Path (Split-Path -Parent $PSScriptRoot) 'tests\assets\corpus'
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

function Write-Obj([string]$Name, [System.Collections.Generic.List[string]]$Lines) {
    $path = Join-Path $OutDir $Name
    [System.IO.File]::WriteAllLines($path, $Lines)
    $v = ($Lines | Where-Object { $_ -like 'v *' }).Count
    $f = ($Lines | Where-Object { $_ -like 'f *' }).Count
    Write-Host ("  {0,-14} {1} verts, {2} faces" -f $Name, $v, $f)
}

# ---------------------------------------------------------------- cube
function New-Cube {
    $L = [System.Collections.Generic.List[string]]::new()
    $L.Add('# unit cube')
    foreach ($p in @(
        @(-1,-1,-1), @(1,-1,-1), @(1,1,-1), @(-1,1,-1),
        @(-1,-1,1), @(1,-1,1), @(1,1,1), @(-1,1,1))) {
        $L.Add("v $(F $p[0]) $(F $p[1]) $(F $p[2])")
    }
    foreach ($q in @(
        '5 6 7 8','1 4 3 2','2 3 7 6','1 5 8 4','4 8 7 3','1 2 6 5')) {
        $L.Add("f $q")
    }
    Write-Obj 'cube.obj' $L
}

# ---------------------------------------------------------------- uv sphere
function New-Sphere([int]$Slices = 48, [int]$Stacks = 24, [double]$Radius = 1.0) {
    $L = [System.Collections.Generic.List[string]]::new()
    $L.Add("# uv sphere r=$Radius $Slices x $Stacks")
    # north pole
    $L.Add("v 0 0 $(F $Radius)")
    $ringStart = @{}
    for ($lat = 1; $lat -le $Stacks - 1; $lat++) {
        $phi = [math]::PI * $lat / $Stacks
        $z = [math]::Cos($phi)
        $r = [math]::Sin($phi)
        $ringStart[$lat] = $L.Count  # 0-based index of first v on this ring
        for ($lon = 0; $lon -lt $Slices; $lon++) {
            $theta = 2.0 * [math]::PI * $lon / $Slices
            $x = $r * [math]::Cos($theta)
            $y = $r * [math]::Sin($theta)
            $L.Add("v $(F ($x * $Radius)) $(F ($y * $Radius)) $(F ($z * $Radius))")
        }
    }
    $south = $L.Count
    $L.Add("v 0 0 $(F (-$Radius))")

    # vertices are 1-based in OBJ; $ringStart stores 0-based index of first 'v'
    # line, but '#' and pole also count as lines, so convert to vertex ordinal.
    # Track vertex ordinal explicitly instead: recompute from structure.
    # north pole = vertex 1; ring lat has first vertex ordinal 2 + (lat-1)*Slices
    function RingV([int]$lat, [int]$lon) {
        $lonWrapped = (($lon % $Slices) + $Slices) % $Slices
        return 2 + (($lat - 1) * $Slices) + $lonWrapped
    }
    $lastRing = $Stacks - 1
    $southOrdinal = 2 + ($lastRing - 1) * $Slices

    # top cap: north pole (1) to first ring
    for ($lon = 0; $lon -lt $Slices; $lon++) {
        $a = RingV 1 $lon
        $b = RingV 1 ($lon + 1)
        $L.Add("f 1 $b $a")
    }
    # middle quads
    for ($lat = 1; $lat -le $lastRing - 1; $lat++) {
        for ($lon = 0; $lon -lt $Slices; $lon++) {
            $a = RingV $lat $lon
            $b = RingV $lat ($lon + 1)
            $c = RingV ($lat + 1) ($lon + 1)
            $d = RingV ($lat + 1) $lon
            $L.Add("f $a $b $c $d")
        }
    }
    # bottom cap: last ring to south pole
    for ($lon = 0; $lon -lt $Slices; $lon++) {
        $a = RingV $lastRing $lon
        $b = RingV $lastRing ($lon + 1)
        $L.Add("f $a $b $southOrdinal")
    }
    Write-Obj 'sphere.obj' $L
}

# ---------------------------------------------------------------- torus
function New-Torus([int]$Major = 48, [int]$Minor = 24,
    [double]$MajorR = 1.0, [double]$MinorR = 0.35) {
    $L = [System.Collections.Generic.List[string]]::new()
    $L.Add("# torus R=$MajorR r=$MinorR $Major x $Minor")
    for ($i = 0; $i -lt $Major; $i++) {
        $u = 2.0 * [math]::PI * $i / $Major
        for ($j = 0; $j -lt $Minor; $j++) {
            $v = 2.0 * [math]::PI * $j / $Minor
            $cx = ($MajorR + $MinorR * [math]::Cos($v)) * [math]::Cos($u)
            $cy = ($MajorR + $MinorR * [math]::Cos($v)) * [math]::Sin($u)
            $cz = $MinorR * [math]::Sin($v)
            $L.Add("v $(F $cx) $(F $cy) $(F $cz)")
        }
    }
    function TV([int]$i, [int]$j) {
        $ii = (($i % $Major) + $Major) % $Major
        $jj = (($j % $Minor) + $Minor) % $Minor
        return $ii * $Minor + $jj + 1
    }
    for ($i = 0; $i -lt $Major; $i++) {
        for ($j = 0; $j -lt $Minor; $j++) {
            $a = TV $i $j
            $b = TV ($i + 1) $j
            $c = TV ($i + 1) ($j + 1)
            $d = TV $i ($j + 1)
            $L.Add("f $a $b $c $d")
        }
    }
    Write-Obj 'torus.obj' $L
}

# ---------------------------------------------------------------- cylinder
function New-Cylinder([int]$Sides = 32, [double]$Radius = 0.6, [double]$Half = 1.0) {
    $L = [System.Collections.Generic.List[string]]::new()
    $L.Add("# capped cylinder")
    for ($k = 0; $k -lt 2; $k++) {
        $z = if ($k -eq 0) { -$Half } else { $Half }
        for ($i = 0; $i -lt $Sides; $i++) {
            $t = 2.0 * [math]::PI * $i / $Sides
            $L.Add("v $(F ($Radius * [math]::Cos($t))) $(F ($Radius * [math]::Sin($t))) $(F $z)")
        }
    }
    # side quads
    for ($i = 0; $i -lt $Sides; $i++) {
        $ni = ($i + 1) % $Sides
        $bl = $i + 1
        $br = $ni + 1
        $tl = $Sides + $i + 1
        $tr = $Sides + $ni + 1
        $L.Add("f $bl $br $tr $tl")
    }
    # caps as triangle fans around centroid vertices
    $vcount = 2 * $Sides
    $bottomC = $vcount + 1
    $L.Add("v 0 0 $(F (-$Half))")
    $vcount++
    $topC = $vcount + 1
    $L.Add("v 0 0 $(F $Half)")
    for ($i = 0; $i -lt $Sides; $i++) {
        $ni = ($i + 1) % $Sides
        $L.Add("f $bottomC $($ni + 1) $($i + 1)")
        $L.Add("f $topC $($Sides + $i + 1) $($Sides + $ni + 1)")
    }
    Write-Obj 'cylinder.obj' $L
}

# ---------------------------------------------------------------- cone
function New-Cone([int]$Sides = 32, [double]$Radius = 0.7, [double]$Height = 1.6) {
    $L = [System.Collections.Generic.List[string]]::new()
    $L.Add('# capped cone')
    for ($i = 0; $i -lt $Sides; $i++) {
        $t = 2.0 * [math]::PI * $i / $Sides
        $L.Add("v $(F ($Radius * [math]::Cos($t))) $(F ($Radius * [math]::Sin($t))) 0")
    }
    $apex = $Sides + 1
    $L.Add("v 0 0 $(F $Height)")
    $base = $Sides + 2
    $L.Add('v 0 0 0')
    for ($i = 0; $i -lt $Sides; $i++) {
        $ni = ($i + 1) % $Sides
        $L.Add("f $($i + 1) $($ni + 1) $apex")
        $L.Add("f $base $($ni + 1) $($i + 1)")
    }
    Write-Obj 'cone.obj' $L
}

# ---------------------------------------------------------------- open plane
function New-Plane([int]$N = 12) {
    $L = [System.Collections.Generic.List[string]]::new()
    $L.Add("# open plane ${N}x${N}")
    for ($y = 0; $y -le $N; $y++) {
        for ($x = 0; $x -le $N; $x++) {
            $px = -1.0 + 2.0 * $x / $N
            $py = -1.0 + 2.0 * $y / $N
            $L.Add("v $(F $px) $(F $py) 0")
        }
    }
    function PV([int]$x, [int]$y) { return $y * ($N + 1) + $x + 1 }
    for ($y = 0; $y -lt $N; $y++) {
        for ($x = 0; $x -lt $N; $x++) {
            $a = PV $x $y
            $b = PV ($x + 1) $y
            $c = PV ($x + 1) ($y + 1)
            $d = PV $x ($y + 1)
            $L.Add("f $a $b $c $d")
        }
    }
    Write-Obj 'plane.obj' $L
}

Write-Host "Writing corpus to $OutDir"
New-Cube
New-Sphere
New-Torus
New-Cylinder
New-Cone
New-Plane
Write-Host 'DONE'
