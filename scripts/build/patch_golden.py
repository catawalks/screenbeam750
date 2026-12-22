#!/usr/bin/env python3
"""patch_golden.py <initramfs dir> - rcS and creds.cgi changes for the golden (shareable) kernel.
No preset access: the web server only starts once a password exists, the same password hash is the
root password for SSH, an SSH key list can live in /opt/wifi/authorized_keys, and the radio is always
brought up so the setup screen (sbsetup) and the web UI can scan."""
import sys, io
g = sys.argv[1]

def sub(s, a, b, what):
    if s.count(a) != 1:
        sys.exit("patch_golden: expected exactly one '%s' (%s), found %d" % (a[:40], what, s.count(a)))
    return s.replace(a, b)

p = g + '/etc/init.d/rcS'
s = io.open(p, encoding='utf-8', newline='').read()
s = sub(s, "  [ -n \"$WU\" ] && [ -n \"$WH\" ] && printf '/:%s:%s\\n' \"$WU\" \"$WH\" > /www/httpd.conf\n",
"""  [ -n "$WU" ] && [ -n "$WH" ] && printf '/:%s:%s\\n' "$WU" "$WH" > /www/httpd.conf
  # GOLDEN: the same password is root's, for SSH (root has no password until setup has run)
  [ -n "$WH" ] && awk -F: -v h="$WH" 'BEGIN{OFS=":"} $1=="root"{$2=h} {print}' /etc/passwd > /etc/passwd.new && cat /etc/passwd.new > /etc/passwd
  rm -f /etc/passwd.new
""", "web login restore")
s = sub(s, "# --- end CONFIG-RESTORE ---\n",
"""# GOLDEN: optional SSH keys kept with the other device-only settings
if [ -s /opt/wifi/authorized_keys ]; then
  mkdir -p /root/.ssh; chmod 700 /root/.ssh
  cp /opt/wifi/authorized_keys /root/.ssh/authorized_keys; chmod 600 /root/.ssh/authorized_keys
fi
# --- end CONFIG-RESTORE ---
""", "end of config restore")
s = sub(s, "/usr/sbin/httpd -h /www -p 80 -c /www/httpd.conf 2>/dev/null &\n",
"""# GOLDEN: no login configured = no web server (httpd without a login line would be open to anyone)
grep -q '^/:[^:]*:.' /www/httpd.conf 2>/dev/null && /usr/sbin/httpd -h /www -p 80 -c /www/httpd.conf 2>/dev/null &
""", "httpd start")
s = sub(s, """if [ "$NANY" = 1 ]; then
  ifconfig $WIFACE up 2>/dev/null
  /usr/sbin/wpa_supplicant -B -Dwext -i$WIFACE -c $WPA 2>/dev/null
  /sbin/udhcpc -b -i $WIFACE -s /usr/share/udhcpc/default.script 2>/dev/null &
fi
""", """# GOLDEN: always start the radio, also with no stored network, so the setup screen can scan and join
ifconfig $WIFACE up 2>/dev/null
/usr/sbin/wpa_supplicant -B -Dwext -i$WIFACE -c $WPA 2>/dev/null
/sbin/udhcpc -b -i $WIFACE -s /usr/share/udhcpc/default.script 2>/dev/null &
""", "wifi start")
io.open(p, 'w', encoding='utf-8', newline='').write(s)

p = g + '/www/cgi-bin/creds.cgi'
s = io.open(p, encoding='utf-8', newline='').read()
s = sub(s, "  /usr/sbin/sbcfg set WEBHASH \"$hash\" 2>/dev/null\n",
"""  /usr/sbin/sbcfg set WEBHASH "$hash" 2>/dev/null
  # GOLDEN: the web password is also root's SSH password
  awk -F: -v h="$hash" 'BEGIN{OFS=":"} $1=="root"{$2=h} {print}' /etc/passwd > /etc/passwd.new && cat /etc/passwd.new > /etc/passwd
  rm -f /etc/passwd.new
""", "creds.cgi save")
s = sub(s, 'if [ "${#np}" -lt 4 ]; then echo "ERR: new password must be at least 4 characters"; exit 0; fi',
           'if [ "${#np}" -lt 8 ]; then echo "ERR: new password must be at least 8 characters"; exit 0; fi', "creds.cgi length")
io.open(p, 'w', encoding='utf-8', newline='').write(s)
print("patch_golden: rcS and creds.cgi patched")
