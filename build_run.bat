echo Building...
echo Cleaning up old object files...
if exist *.o del /q *.o
if exist os.bin del /q os.bin
cl65 -t none -C custom.cfg --start-addr $8000 -o os.bin crt0.s os.c
echo Done.
py test.py