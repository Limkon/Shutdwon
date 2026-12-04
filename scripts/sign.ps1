<#
.SYNOPSIS
    对 ShutdownTray.exe 进行 Authenticode 代码签名。

.DESCRIPTION
    使用 Windows SDK 自带 signtool.exe 签名并添加时间戳。
    支持两种凭据：
      1) PFX 文件（-PfxPath + -PfxPassword）
      2) 证书存储中已安装的证书（-Thumbprint）

.EXAMPLE
    .\scripts\sign.ps1 -FilePath build\Release\ShutdownTray.exe -PfxPath .\cert.pfx -PfxPassword $env:PFX_PASSWORD

.EXAMPLE
    .\scripts\sign.ps1 -FilePath build\Release\ShutdownTray.exe -Thumbprint 0123456789ABCDEF...
#>
[CmdletBinding(DefaultParameterSetName = 'Pfx')]
param(
    [Parameter(Mandatory = $true)]
    [string]$FilePath,

    [Parameter(ParameterSetName = 'Pfx', Mandatory = $true)]
    [string]$PfxPath,

    [Parameter(ParameterSetName = 'Pfx')]
    [string]$PfxPassword,

    [Parameter(ParameterSetName = 'Store', Mandatory = $true)]
    [string]$Thumbprint,

    [string]$TimestampUrl = 'http://timestamp.digicert.com',
    [string]$Description = 'Shutdown Assistant'
)

$ErrorActionPreference = 'Stop'

if (-not (Test-Path $FilePath)) {
    throw "待签名文件不存在: $FilePath"
}

function Find-SignTool {
    $candidates = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin" -Directory -ErrorAction SilentlyContinue |
        Sort-Object Name -Descending |
        ForEach-Object { Join-Path $_.FullName 'x64\signtool.exe' } |
        Where-Object { Test-Path $_ }
    if ($candidates) { return $candidates[0] }
    $onPath = Get-Command signtool.exe -ErrorAction SilentlyContinue
    if ($onPath) { return $onPath.Source }
    throw '未找到 signtool.exe，请安装 Windows 10/11 SDK（含签名工具）。'
}

$signtool = Find-SignTool
Write-Host "使用 signtool: $signtool"

$signArgs = @('sign', '/fd', 'SHA256', '/td', 'SHA256', '/tr', $TimestampUrl, '/d', $Description)

if ($PSCmdlet.ParameterSetName -eq 'Pfx') {
    $signArgs += @('/f', (Resolve-Path $PfxPath).Path)
    if ($PfxPassword) { $signArgs += @('/p', $PfxPassword) }
} else {
    $signArgs += @('/sha1', $Thumbprint)
}

$signArgs += (Resolve-Path $FilePath).Path

& $signtool @signArgs
if ($LASTEXITCODE -ne 0) { throw "签名失败，signtool 退出码 $LASTEXITCODE" }

& $signtool verify /pa /v $FilePath
if ($LASTEXITCODE -ne 0) { throw "签名校验失败，signtool 退出码 $LASTEXITCODE" }

Write-Host '签名完成并通过校验。' -ForegroundColor Green
