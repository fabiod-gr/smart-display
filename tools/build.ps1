# Compile with the Arduino IDE's CLI. Keep paths containing spaces intact
# when ESP32 Arduino 4.0.0 invokes its Windows pre-link batch file.
$ErrorActionPreference = 'Stop'
$cli = "$env:LOCALAPPDATA\Programs\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe"
if (-not (Test-Path -LiteralPath $cli)) {
    $cli = (Get-Command arduino-cli.exe).Source
}
$sketch = (Resolve-Path -LiteralPath "$PSScriptRoot\..\SmartDisplayFirmware").Path
$prelink = 'recipe.hooks.linking.prelink.1.pattern=cmd /c call {tools.configure_link_libs.cmd} "{build.path}" "{compiler.sdk.path}"'
if (-not $PSNativeCommandArgumentPassing -or $PSNativeCommandArgumentPassing -eq 'Legacy') {
    $prelink = $prelink.Replace('"', '\"')
}
& $cli --config-file "$env:USERPROFILE\.arduinoIDE\arduino-cli.yaml" compile --fqbn esp32:esp32:esp32s3:PartitionScheme=no_ota --jobs 4 $sketch --build-property $prelink
exit $LASTEXITCODE
