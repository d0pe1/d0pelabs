<#
.SYNOPSIS
  A throwaway Ubuntu 24.04 Hyper-V VM for building and testing FDAM on Linux.

.DESCRIPTION
  create   Ubuntu 24.04 cloud image (SHA-256 checked) -> Gen2 VM "fdam-build" (4 vCPU, 4 GB, 30 GB disk), NICs:
             mgmt on the internal switch "fdam-bld" (host 10.78.0.1, guest 10.78.0.2) for SSH from the host;
             wan  on "Default Switch" for apt, git and the Rack SDK download.
           A host firewall rule blocks every connection the guest starts toward the host on fdam-bld.
           SSH: ssh -i ~/.ssh/id_ed25519_fdambld fdam@10.78.0.2
  remove   deletes the VM, its disks, the switch, its host address, the firewall rule and the SSH key.

  Needs an elevated PowerShell. Touches no other VM or switch. -ImageDir holds the downloaded cloud image
  (intermediate data: use a scratch folder and delete it afterwards).
  Adapted from d0pe.labs.digitone.II tools/sandbox/dn2-sandbox.ps1; qcow2_to_vhd.py is copied from there (d7d4f39).
#>
param(
    [Parameter(Mandatory)][ValidateSet('create', 'remove')][string]$Action,
    [string]$ImageDir
)
$ErrorActionPreference = 'Stop'
$Vm = 'fdam-build'
$SwName = 'fdam-bld'
$HostIf = "vEthernet ($SwName)"
$FwRule = 'fdam-bld-block-guest-to-host'
$DiskDir = Join-Path (Get-VMHost).VirtualHardDiskPath $Vm
$Key = Join-Path $HOME '.ssh\id_ed25519_fdambld'
$MacMgmt = '00155D780002'
$MacWan = '00155D780003'
$ImgUrl = 'https://cloud-images.ubuntu.com/noble/current'
$ImgName = 'noble-server-cloudimg-amd64.img'

switch ($Action) {
    'create' {
        if (Get-VM -Name $Vm -ErrorAction SilentlyContinue) { throw "$Vm already exists" }
        if (-not $ImageDir) { throw '-ImageDir is required' }
        New-Item -ItemType Directory -Force $ImageDir, $DiskDir | Out-Null

        # 1. image, verified against Canonical's SHA256SUMS
        $img = Join-Path $ImageDir $ImgName
        $sums = Invoke-RestMethod "$ImgUrl/SHA256SUMS"
        $want = ($sums -split "`n" | Where-Object { $_ -match "\*$([regex]::Escape($ImgName))$" }) -replace ' .*', ''
        if (-not (Test-Path $img) -or (Get-FileHash $img).Hash -ne $want.ToUpper()) {
            Invoke-WebRequest "$ImgUrl/$ImgName" -OutFile $img
        }
        if ((Get-FileHash $img).Hash -ne $want.ToUpper()) { throw "image hash mismatch" }
        Write-Host "image ok: $want"

        # 2. qcow2 -> fixed VHD -> dynamic VHDX, 30 GB
        $vhd = Join-Path $DiskDir 'base.vhd'
        $vhdx = Join-Path $DiskDir "$Vm.vhdx"
        py -3 (Join-Path $PSScriptRoot 'qcow2_to_vhd.py') $img $vhd
        if ($LASTEXITCODE) { throw 'conversion failed' }
        Convert-VHD -Path $vhd -DestinationPath $vhdx -VHDType Dynamic
        Remove-Item $vhd
        Resize-VHD -Path $vhdx -SizeBytes 30GB

        # 3. SSH key for the guest user 'fdam'
        if (-not (Test-Path $Key)) { ssh-keygen -q -t ed25519 -N '' -C 'fdam-build' -f $Key }
        $pub = (Get-Content "$Key.pub" -Raw).Trim()

        # 4. NoCloud seed: a small FAT disk labelled CIDATA
        $seed = Join-Path $DiskDir 'seed.vhdx'
        New-VHD -Path $seed -SizeBytes 64MB -Dynamic | Out-Null
        $disk = Mount-VHD -Path $seed -Passthru | Get-Disk
        Initialize-Disk -Number $disk.Number -PartitionStyle MBR
        $part = New-Partition -DiskNumber $disk.Number -UseMaximumSize -AssignDriveLetter
        Format-Volume -Partition $part -FileSystem FAT -NewFileSystemLabel CIDATA -Confirm:$false | Out-Null
        $root = "$($part.DriveLetter):\"
        Set-Content -NoNewline -Encoding ascii (Join-Path $root 'meta-data') "instance-id: $Vm-$(Get-Date -Format yyyyMMddHHmmss)`nlocal-hostname: $Vm`n"
        Set-Content -NoNewline -Encoding ascii (Join-Path $root 'user-data') @"
#cloud-config
users:
  - name: fdam
    groups: [sudo]
    shell: /bin/bash
    sudo: "ALL=(ALL) NOPASSWD:ALL"
    lock_passwd: true
    ssh_authorized_keys: ["$pub"]
ssh_pwauth: false
runcmd:
  - [touch, /etc/cloud/cloud-init.disabled]

"@
        Set-Content -NoNewline -Encoding ascii (Join-Path $root 'network-config') @"
version: 2
ethernets:
  mgmt:
    match: {macaddress: "00:15:5d:78:00:02"}
    set-name: mgmt
    dhcp4: false
    addresses: [10.78.0.2/24]
  wan:
    match: {macaddress: "00:15:5d:78:00:03"}
    set-name: wan
    dhcp4: true

"@
        Dismount-VHD -Path $seed

        # 5. host side of the management network
        if (-not (Get-VMSwitch -Name $SwName -ErrorAction SilentlyContinue)) {
            New-VMSwitch -Name $SwName -SwitchType Internal | Out-Null
        }
        if (-not (Get-NetIPAddress -InterfaceAlias $HostIf -IPAddress 10.78.0.1 -ErrorAction SilentlyContinue)) {
            New-NetIPAddress -InterfaceAlias $HostIf -IPAddress 10.78.0.1 -PrefixLength 24 | Out-Null
        }
        if (-not (Get-NetFirewallRule -Name $FwRule -ErrorAction SilentlyContinue)) {
            New-NetFirewallRule -Name $FwRule -DisplayName 'fdam-build: block guest-initiated traffic to host' `
                -Direction Inbound -Action Block -InterfaceAlias $HostIf | Out-Null
        }

        # 6. the VM
        New-VM -Name $Vm -Generation 2 -MemoryStartupBytes 4GB -VHDPath $vhdx | Out-Null
        Get-VMNetworkAdapter -VMName $Vm | Remove-VMNetworkAdapter
        Add-VMNetworkAdapter -VMName $Vm -Name mgmt -SwitchName $SwName -StaticMacAddress $MacMgmt
        Add-VMNetworkAdapter -VMName $Vm -Name wan -SwitchName 'Default Switch' -StaticMacAddress $MacWan
        Set-VM -Name $Vm -ProcessorCount 4 -StaticMemory -AutomaticCheckpointsEnabled $false `
            -AutomaticStartAction Nothing -AutomaticStopAction ShutDown -CheckpointType Standard
        Add-VMHardDiskDrive -VMName $Vm -Path $seed
        Set-VMFirmware -VMName $Vm -EnableSecureBoot On -SecureBootTemplate MicrosoftUEFICertificateAuthority `
            -FirstBootDevice (Get-VMHardDiskDrive -VMName $Vm | Where-Object Path -eq $vhdx)
        Disable-VMIntegrationService -VMName $Vm -Name 'Guest Service Interface'
        Start-VM -Name $Vm
        Write-Host "started; ssh -i $Key fdam@10.78.0.2 once cloud-init is done"
    }
    'remove' {
        if (Get-VM -Name $Vm -ErrorAction SilentlyContinue) {
            Stop-VM -Name $Vm -TurnOff -Force -ErrorAction SilentlyContinue
            Get-VMSnapshot -VMName $Vm | Remove-VMSnapshot
            Remove-VM -Name $Vm -Force
        }
        if (Test-Path $DiskDir) { Remove-Item -Recurse -Force $DiskDir }
        Get-NetFirewallRule -Name $FwRule -ErrorAction SilentlyContinue | Remove-NetFirewallRule
        if (Get-VMSwitch -Name $SwName -ErrorAction SilentlyContinue) { Remove-VMSwitch -Name $SwName -Force }
        Remove-Item -Force -ErrorAction SilentlyContinue $Key, "$Key.pub"
        Write-Host "removed $Vm, $SwName, firewall rule and key"
    }
}
