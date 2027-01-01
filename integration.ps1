param([switch]$Remove)
$ErrorActionPreference = 'Stop'
$exe = Join-Path $PSScriptRoot 'MyPic.exe'
$classes = 'HKCU:\Software\Classes'
$prog = 'MyPic.Image'
$app = 'HKCU:\Software\MyPic\Capabilities'
$registered = 'HKCU:\Software\RegisteredApplications'
$extensions = '.jpg','.jpeg','.jpe','.jfif','.png','.bmp','.gif','.tiff','.tif','.ico','.webp','.heif','.heic','.avif','.wdp','.jxr'
$extensions += '.cr2','.cr3','.nef','.nrw','.arw','.dng','.raf','.rw2','.orf','.pef','.srw','.raw'
function Set-ViewerValue($key,$name,$value) {
    if (!(Test-Path -LiteralPath $key)) { [void](New-Item -Path $key -Force) }
    if ($name -eq '(default)') { Set-Item -LiteralPath $key -Value $value }
    else { [void](New-ItemProperty -LiteralPath $key -Name $name -PropertyType String -Value $value -Force) }
}
if ($Remove) {
    # Include optional formats only when cleaning up selections made in Settings.
    $extensions += '.psd','.ai','.svg','.zip','.cbz','.7z','.cb7','.rar','.cbr'
    $extensions += '.tar','.tgz','.gz','.xz','.bz2','.zst','.txz','.tbz','.tbz2','.tzst'
    $previous = Get-Item -LiteralPath "$app\PreviousAssociations" -ErrorAction SilentlyContinue
    foreach ($ext in $extensions) {
        $key = Get-Item -LiteralPath "$classes\$ext" -ErrorAction SilentlyContinue
        if ($key -and $key.GetValue('') -eq $prog) {
            $saved = if ($previous) { $previous.GetValue($ext) }
            $editable = [Microsoft.Win32.Registry]::CurrentUser.OpenSubKey("Software\Classes\$ext", $true)
            try {
                if ($saved -like '=*') { $editable.SetValue('', $saved.Substring(1), [Microsoft.Win32.RegistryValueKind]::String) }
                else { $editable.DeleteValue('', $false) }
            } finally { $editable.Close() }
        }
        $verb = "$classes\SystemFileAssociations\$ext\shell\MyPic.Open"
        if (Test-Path -LiteralPath $verb) { Remove-Item -LiteralPath $verb -Recurse -Force }
        Remove-ItemProperty -LiteralPath "$classes\$ext\OpenWithProgids" -Name $prog -ErrorAction SilentlyContinue
    }
    Remove-ItemProperty -LiteralPath $registered -Name MyPic -ErrorAction SilentlyContinue
    foreach ($key in "$classes\$prog",$app) {
        if (Test-Path -LiteralPath $key) { Remove-Item -LiteralPath $key -Recurse -Force }
    }
} else {
    if (!(Test-Path -LiteralPath $exe)) { throw 'Keep integration.ps1 next to MyPic.exe.' }
    Set-ViewerValue "$classes\$prog" '(default)' 'MyPic Image'
    Set-ViewerValue "$classes\$prog\DefaultIcon" '(default)' ('"{0}",0' -f $exe)
    $command = '"{0}" "%1"' -f $exe
    Set-ViewerValue "$classes\$prog\shell" '(default)' 'open'
    Set-ViewerValue "$classes\$prog\shell\open\command" '(default)' $command
    Set-ViewerValue $app ApplicationName MyPic
    Set-ViewerValue $app ApplicationIcon ('"{0}",0' -f $exe)
    Set-ViewerValue $app ApplicationDescription 'Local image viewer'
    Set-ViewerValue $registered MyPic 'Software\MyPic\Capabilities'
    foreach ($ext in $extensions) {
        Set-ViewerValue "$app\FileAssociations" $ext $prog
        Set-ViewerValue "$classes\$ext\OpenWithProgids" $prog ''
        $verb = "$classes\SystemFileAssociations\$ext\shell\MyPic.Open"
        Set-ViewerValue "$verb\command" '(default)' $command
        Set-ViewerValue $verb Icon ('"{0}",0' -f $exe)
        Set-ViewerValue $verb '(default)' '用 MyPic 打开'
    }
}
Add-Type -Namespace Viewer -Name Shell -MemberDefinition '[System.Runtime.InteropServices.DllImport("shell32.dll")] public static extern void SHChangeNotify(int eventId, uint flags, System.IntPtr a, System.IntPtr b);'
[Viewer.Shell]::SHChangeNotify(0x08000000,0,[IntPtr]::Zero,[IntPtr]::Zero)
