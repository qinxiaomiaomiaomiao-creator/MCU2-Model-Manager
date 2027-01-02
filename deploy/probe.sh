#!/bin/sh
# On the car, as root; changes nothing. What the app relies on and could not be checked at the desk.
PATH=$PATH:/sbin:/usr/sbin:/usr/local/bin:/usr/bin:/bin; export PATH
P=/usr/tesla/UI/assets/ap_visualization.zip
echo "== package"; ls -l $P; sha256sum $P; grep ap_visualization /proc/self/mountinfo || echo "not covered"
echo "== space"; df -h /home /run; ls -l /home/apviz_backup 2>/dev/null
echo "== renderer"; grep -E 'load_ego|set_wheel_type|Loading ego|avg frame' /var/log/apviz/current | tail -6; ls /var/log/apviz
echo "== gear (P is expected while parked)"
ldvs 2>/dev/null | tr ',' '\n' | grep -iE 'shift|gear|park' | head -40 | while read -r n; do echo "$n = $(timeout 2 lv "$n" 2>&1 | head -c 120)"; done
echo "== downloads"; curl --version | head -1
for u in "https://github.com/qinxiaomiaomiaomiao-creator/tesla-apviz-models.git/info/refs?service=git-upload-pack" https://raw.githubusercontent.com/qinxiaomiaomiaomiao-creator/tesla-apviz-models/HEAD/apviz.json \
         https://api.github.com/repos/qinxiaomiaomiaomiao-creator/tesla-apviz-models/commits/HEAD "https://gitlab.com/gitlab-org/gitlab-test.git/info/refs?service=git-upload-pack"; do
    curl -sL -m 40 -o /dev/null -w "%{http_code} %{size_download} bytes %{time_total} s  $u\n" "$u"
done
