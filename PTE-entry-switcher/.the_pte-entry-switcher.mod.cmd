savedcmd_the_pte-entry-switcher.mod := printf '%s\n'   pte-entry-switcher.o lib/scth.o | awk '!x[$$0]++ { print("./"$$0) }' > the_pte-entry-switcher.mod
