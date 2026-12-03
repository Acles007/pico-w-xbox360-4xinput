$proj = $PSScriptRoot
$env:PATH = "$proj\tools\arm-gnu-toolchain\bin;C:\Program Files\CMake\bin;$env:LOCALAPPDATA\Microsoft\WinGet\Packages\Ninja-build.Ninja_Microsoft.Winget.Source_8wekyb3d8bbwe;$env:LOCALAPPDATA\Microsoft\WinGet\Links;$env:PATH"

cmake -B "$proj\build" -G Ninja `
  -DPICO_BOARD=pico_w `
  -DPICO_SDK_PATH="$proj/pico-sdk" `
  -DPICO_TOOLCHAIN_PATH="$proj/tools/arm-gnu-toolchain" `
  -Dpioasm_DIR="$proj/tools/pico-sdk-tools/pioasm" `
  -Dpicotool_DIR="$proj/tools/picotool/picotool"

cmake --build "$proj\build"
