# Localiza o GStreamer e coloca as DLLs no PATH desta janela.
$gst = @(
    $env:GSTREAMER_1_0_ROOT_MSVC_X86_64,
    "$env:ProgramFiles\gstreamer\1.0\msvc_x86_64",
    "$env:LOCALAPPDATA\Programs\gstreamer\1.0\msvc_x86_64",
    "C:\gstreamer\1.0\msvc_x86_64"
) | Where-Object { $_ -and (Test-Path "$_\bin\gst-launch-1.0.exe") } | Select-Object -First 1
if (-not $gst) { throw "GStreamer nao encontrado. Instale: winget install gstreamerproject.gstreamer" }
$gst = $gst.TrimEnd('\')
$env:PATH = "$gst\bin;$env:PATH"
