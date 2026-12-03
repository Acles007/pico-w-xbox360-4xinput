$out = "C:\Users\acles007\Documents\edgar\xbox360_4xinput_plugin\XBOX360_SDK_21256.3.exe"
$url = "https://archive.org/download/xbox-360-sdk-21256.3_202302/XBOX360%20SDK%2021256.3.exe"

Write-Host "Descargando Xbox 360 SDK (XDK 21256.3) [1.42 GB] con soporte de reanudacion..."
curl.exe -L --retry 20 --retry-delay 5 -C - -o $out $url

if ($LASTEXITCODE -eq 0) {
    Write-Host "Descarga completada: $out"
    Write-Host "Iniciando instalador del XDK 21256.3..."
    Start-Process -FilePath $out
}
