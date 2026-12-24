#!/usr/bin/env python3
"""patch_rss.py <staged usr/local/bin dir> : text edits to the staged menu scripts (the stock files are untouched).
R1 (2026-12-13): HomeMenu_noDB.rss <BackgroundDark> returns "yes" unless another AP is current, i.e. "darken what is
    already on screen" - on our boot-to-menu path that is the stale 'System Loading' splash. When no AP is current
    (CurrentAP null/empty) return "no" so the menu paints its own backdrop (home_menu/skin4/image/HomeMenu_BG.fsp).
R2 (2026-12-13): setup.rss ignores Return on its tab row (nothing to go back to on this product). Make it open the
    home menu: menuCmd("MenuBarAP", "TopMenu", <home rss>, "")."""
import sys, os
if not os.environ.get("MC_EXPERIMENTAL"):
    print("patch_rss: R1/R2 are opt-in (MC_EXPERIMENTAL=1); tested 2026-12-13 with no visible effect - skipped"); sys.exit(0)
root = sys.argv[1]
p = os.path.join(root, 'home_menu/skin4/scripts/HomeMenu_noDB.rss')
s = open(p, encoding='latin-1').read()
old = '''			}else if(CurrentAP=="PhotoPlaybackAP"){
				ret = "no";
			}
		</script>
	</BackgroundDark>'''
new = '''			}else if(CurrentAP=="PhotoPlaybackAP"){
				ret = "no";
			}
			if (CurrentAP == null || CurrentAP == "") {
				ret = "no";
			}
			ret;
		</script>
	</BackgroundDark>'''
if new in s: print('R1 already applied')
elif old in s:
    s = s.replace(old, new, 1); open(p, 'w', encoding='latin-1', newline='').write(s); print('R1 home backdrop applied')
else: raise SystemExit('R1: HomeMenu_noDB.rss does not look as expected')

p = os.path.join(root, 'setup_menu/skin4/scripts/setup.rss')
s = open(p, encoding='latin-1').read()
old = '''		else {
			handle = "true";
		}
	}

	handle;
</onUserInput>'''
new = '''		else {
			handle = "true";
		}
	}
	else if ("return" == userInput) {
		menuCmd("MenuBarAP", "TopMenu", "rss_file://./home_menu/skin4/scripts/HomeMenu_noDB.rss", "");
		handle = "true";
	}

	handle;
</onUserInput>'''
if new in s: print('R2 already applied')
elif s.count(old) == 1:
    open(p, 'w', encoding='latin-1', newline='').write(s.replace(old, new, 1)); print('R2 setup return->home applied')
else: raise SystemExit('R2: setup.rss does not look as expected (%d matches)' % s.count(old))
