sysctl -w net.ipv4.ip_forward=1
sudo ip a add 192.168.2.1/24 dev enxf8e43b6424a5

echo "ssh pi@192.168.2.20"
echo "pswd: raspberry"
