#!/bin/bash
# open the browser, plug the stick, navigate to media/Video (focus on the first file); extra keys may follow as args
bash <repo>/src/mc/tools-keys.sh right enter | tail -1
bash <repo>/src/mc/tools-plug.sh | tail -1
GAP=4 bash <repo>/src/mc/tools-keys.sh home enter enter enter right right enter right right enter "$@" | tail -1
