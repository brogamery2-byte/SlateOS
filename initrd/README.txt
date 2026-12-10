This is the SlateOS initial ramdisk.

Everything in this folder tree is packed into a tar archive when the kernel is
built, and the archive is part of the kernel file. At boot it appears as the
file system at /. It is read-only. Programs are in /bin.

The one place you can write is /tmp, which is a separate RAM disk. Files there
disappear when the machine restarts.

Try:
  ls /
  ls /bin
  cat /etc/motd
  write /tmp/note.txt hello from SlateOS
  cat /tmp/note.txt
  wc /README.txt
