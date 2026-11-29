savedcmd_timerleds.mod := printf '%s\n'   timerleds.o | awk '!x[$$0]++ { print("./"$$0) }' > timerleds.mod
