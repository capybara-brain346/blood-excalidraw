# Installs BloodDraw on Windows 10 and 11. No administrator rights are necessary.
#   irm https://raw.githubusercontent.com/capybara-brain346/blood-excalidraw/main/install.ps1 | iex
#
#   $env:BLOODDRAW_VERSION = '0.1.0'   install this version, not the latest
#   $env:BLOODDRAW_UNINSTALL = '1'     remove the program; drawings stay
#
# Files: %LOCALAPPDATA%\Programs\BloodDraw, which goes on the user PATH.

# `iex` runs in the caller's session, so everything stays inside this block, and errors use
# `throw`: `exit` would close the person's window.
& {
    $ErrorActionPreference = 'Stop'
    $ProgressPreference = 'SilentlyContinue'   # the progress bar makes PowerShell 5 downloads very slow
    [Net.ServicePointManager]::SecurityProtocol = [Net.ServicePointManager]::SecurityProtocol -bor [Net.SecurityProtocolType]::Tls12

    $repo = 'capybara-brain346/blood-excalidraw'
    $dir = Join-Path $env:LOCALAPPDATA 'Programs\BloodDraw'

    # Reads and writes PATH without expanding %VARIABLES% that other programs put there.
    function Set-UserPath([scriptblock]$Change) {
        $key = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey('Environment', $true)
        try {
            $old = [string]$key.GetValue('Path', '', 'DoNotExpandEnvironmentNames')
            $new = (& $Change @($old -split ';' | Where-Object { $_ })) -join ';'
            if ($new -ne $old) {
                $key.SetValue('Path', $new, 'ExpandString')
                # Setting any variable this way tells open programs that the environment changed.
                [Environment]::SetEnvironmentVariable('BLOODDRAW_REFRESH', $null, 'User')
            }
        } finally { $key.Close() }
    }

    if ($env:BLOODDRAW_UNINSTALL) {
        if (Test-Path -LiteralPath $dir) { Remove-Item -LiteralPath $dir -Recurse -Force }
        Set-UserPath { param($list) $list | Where-Object { $_ -ne $dir } }
        Write-Host 'BloodDraw is removed. Your drawings and .blooddraw folder are still there.'
        return
    }

    if (-not [Environment]::Is64BitOperatingSystem) { throw 'BloodDraw needs 64-bit Windows.' }
    if ([Environment]::OSVersion.Version.Major -lt 10) { throw 'BloodDraw needs Windows 10 or 11.' }

    # Windows on ARM runs the x64 build through its own emulation.
    $file = 'blooddraw-windows-x64.zip'
    $base = if ($env:BLOODDRAW_BASE_URL) { $env:BLOODDRAW_BASE_URL }
        elseif ($env:BLOODDRAW_VERSION) { "https://github.com/$repo/releases/download/v$($env:BLOODDRAW_VERSION -replace '^v', '')" }
        else { "https://github.com/$repo/releases/latest/download" }

    $tmp = Join-Path ([IO.Path]::GetTempPath()) ('blooddraw-' + [guid]::NewGuid())
    New-Item -ItemType Directory -Path $tmp | Out-Null
    try {
        Write-Host "Downloading $file"
        $zip = Join-Path $tmp $file
        $sums = Join-Path $tmp 'SHA256SUMS.txt'
        Invoke-WebRequest -UseBasicParsing "$base/$file" -OutFile $zip
        Invoke-WebRequest -UseBasicParsing "$base/SHA256SUMS.txt" -OutFile $sums

        $want = Get-Content $sums | ForEach-Object { $p = $_ -split '\s+'; if ($p[1] -eq $file) { $p[0] } }
        if (-not $want) { throw "SHA256SUMS.txt has no line for $file." }
        if ((Get-FileHash -Algorithm SHA256 $zip).Hash -ne $want) { throw "The checksum of $file is wrong. Nothing was installed." }

        Expand-Archive -LiteralPath $zip -DestinationPath $tmp
        $from = Join-Path $tmp 'blooddraw'
        if (-not (Test-Path (Join-Path $from 'blooddraw.exe'))) { throw 'The archive does not contain the program.' }

        if (Test-Path -LiteralPath $dir) {
            try { Remove-Item -LiteralPath $dir -Recurse -Force }
            catch { throw "Close BloodDraw, then run the installer again. ($_)" }
        }
        New-Item -ItemType Directory -Force -Path (Split-Path $dir) | Out-Null
        Copy-Item -LiteralPath $from -Destination $dir -Recurse
    } finally {
        Remove-Item -LiteralPath $tmp -Recurse -Force -ErrorAction SilentlyContinue
    }

    $version = & (Join-Path $dir 'blooddraw.exe') --version
    if ($LASTEXITCODE -ne 0) { throw "The program is in $dir but does not start." }

    Set-UserPath { param($list) if ($list -contains $dir) { $list } else { @($list) + $dir } }
    if (($env:Path -split ';') -notcontains $dir) { $env:Path = "$env:Path;$dir" }
    Write-Host "Installed $version"
    Write-Host 'Run: blooddraw'
}
