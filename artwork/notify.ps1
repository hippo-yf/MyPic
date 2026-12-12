param([Parameter(Mandatory)][string]$Executable)
$ErrorActionPreference = 'Stop'
$path = (Get-Item -LiteralPath $Executable).FullName
Add-Type -Namespace Viewer -Name IconUpdate -MemberDefinition '
    [System.Runtime.InteropServices.DllImport("shell32.dll", CharSet=System.Runtime.InteropServices.CharSet.Unicode)]
    public static extern void SHChangeNotify(int eventId, uint flags, string path, System.IntPtr extra);'
# SHCNE_UPDATEITEM, SHCNF_PATHW | SHCNF_FLUSH
[Viewer.IconUpdate]::SHChangeNotify(0x2000,0x1005,$path,[IntPtr]::Zero)
