$ErrorActionPreference = 'Stop'
# Run from the Flutter project directory (contains pubspec.yaml).
if (-not (Test-Path 'pubspec.yaml')) {
    throw 'Run from the Flutter project directory.'
}
$manifestPath = Join-Path (Get-Location) 'android\app\src\main\AndroidManifest.xml'
if (-not (Test-Path $manifestPath)) {
    throw 'AndroidManifest.xml not found.'
}

# Load before changing any files.
$manifest = New-Object System.Xml.XmlDocument
$manifest.PreserveWhitespace = $true
$manifest.Load($manifestPath)
$ns = 'http://schemas.android.com/apk/res/android'
$root = $manifest.DocumentElement
if ($root.LocalName -ne 'manifest') { throw 'Invalid Android manifest.' }

& flutter pub add geolocator
if ($LASTEXITCODE -ne 0) { throw 'flutter pub add geolocator failed.' }

$changed = $false
$permissions = @('android.permission.ACCESS_COARSE_LOCATION',
                 'android.permission.ACCESS_FINE_LOCATION')
foreach ($name in $permissions) {
    $nodes = @($root.SelectNodes('uses-permission') | Where-Object {
        $_.GetAttribute('name', $ns) -eq $name
    })
    if ($nodes.Count -eq 0) {
        $node = $manifest.CreateElement('uses-permission')
        $attr = $manifest.CreateAttribute('android', 'name', $ns)
        $attr.Value = $name
        [void]$node.Attributes.Append($attr)
        $app = $root.SelectSingleNode('application')
        if ($null -ne $app) { [void]$root.InsertBefore($node, $app) }
        else { [void]$root.AppendChild($node) }
        $changed = $true
    }
    else {
        # BLE-only manifests may limit these permissions to Android <= 30.
        foreach ($node in $nodes) {
            if ($node.HasAttribute('maxSdkVersion', $ns)) {
                $node.RemoveAttribute('maxSdkVersion', $ns)
                $changed = $true
            }
        }
    }
}
if ($changed) {
    $manifest.Save($manifestPath)
    Write-Host 'Android location permissions updated.'
}
else { Write-Host 'Android location permissions already set.' }
Write-Host 'Setup complete. Stop the running app and rebuild.'
