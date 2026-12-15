param(
    [Parameter(Mandatory=$true)][string]$Signer,
    [Parameter(Mandatory=$true)][string]$Output,
    [string]$Certificate
)
$ErrorActionPreference = 'Stop'
if (Test-Path -LiteralPath $Output) { throw 'Choose a new ZXP path.' }
$temporary = !$Certificate
if ($temporary) {
    $Certificate = Join-Path $env:TEMP ([guid]::NewGuid().ToString('N')+'.p12')
    $password = [guid]::NewGuid().ToString('N')
} else {
    $password = $env:SHIFTLOOM_ZXP_PASSWORD
    if (!$password) { throw 'Supply the certificate password in SHIFTLOOM_ZXP_PASSWORD.' }
}
try {
    if ($temporary) {
        & $Signer -selfSignedCert GR Attica Shiftloom Shiftloom $password $Certificate -validityDays 1825
        if ($LASTEXITCODE) {throw 'Failed to create a self-signed certificate.'}
    }
    & $Signer -sign "$PSScriptRoot\..\..\after_effects\cep" $Output $Certificate $password
    if ($LASTEXITCODE) {throw 'ZXP signing failed.'}
    & $Signer -verify $Output
    if ($LASTEXITCODE) {throw 'ZXP signature verification failed.'}
} finally {
    if ($temporary -and (Test-Path -LiteralPath $Certificate)) {Remove-Item -LiteralPath $Certificate}
}
