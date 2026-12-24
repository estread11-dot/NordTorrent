# Только для песочницы: ставит виртуальную сетевую карту Windows (KM-TEST) и даёт ей имя, например как у VPN.
param([string]$Name = 'Mullvad', [string[]]$Address = @('10.64.0.5', '10.64.0.6'))
$ErrorActionPreference = 'Stop'
if ($env:USERNAME -ne 'WDAGUtilityAccount') { throw 'Этот сценарий работает только внутри «Песочницы Windows».' }
Add-Type @'
using System; using System.ComponentModel; using System.Runtime.InteropServices; using System.Text;
public static class NetCard {
  [StructLayout(LayoutKind.Sequential)] struct Info { public int Size; public Guid Class; public int Inst; public IntPtr Reserved; }
  [DllImport("setupapi.dll", SetLastError=true)] static extern IntPtr SetupDiCreateDeviceInfoList(ref Guid c, IntPtr w);
  [DllImport("setupapi.dll", SetLastError=true, CharSet=CharSet.Unicode)] static extern bool SetupDiCreateDeviceInfoW(IntPtr s, string n, ref Guid c, string d, IntPtr w, int f, ref Info i);
  [DllImport("setupapi.dll", SetLastError=true, CharSet=CharSet.Unicode)] static extern bool SetupDiSetDeviceRegistryPropertyW(IntPtr s, ref Info i, int p, byte[] b, int n);
  [DllImport("setupapi.dll", SetLastError=true)] static extern bool SetupDiCallClassInstaller(int f, IntPtr s, ref Info i);
  [DllImport("newdev.dll", SetLastError=true, CharSet=CharSet.Unicode)] static extern bool UpdateDriverForPlugAndPlayDevicesW(IntPtr w, string id, string inf, int f, out bool reboot);
  static void Need(bool ok, string what) { if (!ok) throw new Win32Exception(Marshal.GetLastWin32Error(), what + ": " + new Win32Exception(Marshal.GetLastWin32Error()).Message); }
  public static void Add() {
    var net = new Guid("4d36e972-e325-11ce-bfc1-08002be10318");
    IntPtr set = SetupDiCreateDeviceInfoList(ref net, IntPtr.Zero);
    var i = new Info(); i.Size = Marshal.SizeOf(typeof(Info));
    Need(SetupDiCreateDeviceInfoW(set, "Net", ref net, null, IntPtr.Zero, 1, ref i), "создание устройства");
    byte[] id = Encoding.Unicode.GetBytes("*msloop\0\0");
    Need(SetupDiSetDeviceRegistryPropertyW(set, ref i, 1, id, id.Length), "имя устройства");
    Need(SetupDiCallClassInstaller(0x19, set, ref i), "регистрация устройства");
    bool reboot;
    Need(UpdateDriverForPlugAndPlayDevicesW(IntPtr.Zero, "*msloop", Environment.GetFolderPath(Environment.SpecialFolder.Windows) + "\\INF\\netloop.inf", 1, out reboot), "установка драйвера");
  }
}
'@
$known = @(Get-NetAdapter -IncludeHidden -ErrorAction SilentlyContinue | ForEach-Object InterfaceGuid)
[NetCard]::Add()
for ($i = 0; $i -lt 60 -and -not ($card = Get-NetAdapter -ErrorAction SilentlyContinue | Where-Object { $_.InterfaceDescription -like '*KM-TEST*' -and $_.InterfaceGuid -notin $known } | Select-Object -First 1); $i++) { Start-Sleep -Milliseconds 500 }
if (-not $card) { throw 'Сетевая карта не появилась' }
Rename-NetAdapter -InputObject $card -NewName $Name
foreach ($a in $Address) { New-NetIPAddress -InterfaceAlias $Name -IPAddress $a -PrefixLength 24 | Out-Null }
for ($i = 0; $i -lt 60 -and @(Get-NetIPAddress -InterfaceAlias $Name -AddressFamily IPv4 | Where-Object AddressState -ne 'Preferred').Count; $i++) { Start-Sleep -Milliseconds 500 }
"Карта «$Name»: $((Get-NetIPAddress -InterfaceAlias $Name -AddressFamily IPv4).IPAddress -join ', ')"
