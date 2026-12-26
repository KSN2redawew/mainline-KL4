# SSH Connection

## USB SSH (recommended)
When booted into Arch Linux, the phone creates a USB network interface (`usb0`) at `192.168.7.2`.

### Windows (PowerShell as Admin)
Find the USB NCM/RNDIS adapter name with `Get-NetAdapter`, then assign a static IP:
```powershell
New-NetIPAddress -InterfaceAlias "Ethernet 4" -IPAddress 192.168.7.1 -PrefixLength 24
```
Connect:
```powershell
ssh KSN@192.168.7.2
# or
ssh root@192.168.7.2
```
Default password for both `KSN` and `root` is `1`.

### Linux
```sh
sudo ip addr add 192.168.7.1/24 dev usb0
ssh KSN@192.168.7.2
```

## Wi-Fi SSH
Check the phone IP inside terminal:
```sh
ip -4 -br addr show wlan0
```
Then connect from your PC:
```sh
ssh KSN@<phone-ip>
```
