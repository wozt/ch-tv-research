import hashlib, sys
D=open('analysis/dump/mmcblk0.bin','rb')
# name, start_sector, sectors (from partition map)
parts=[("MBOOT",4096,6144),("MPOOL",10240,4096),("MBOOTBAK",32768,6144),
("certificate",81920,65536),("customer",147456,307200),("customerbackup",454656,65536),
("brickbackup",520192,65536),("brickreserve",585728,10240),("RTPM",595968,2048),
("KL",598016,24576),("dtb",622592,2048),("RFS",624640,53248),("optee",677888,12288),
("armfw",690176,128),("cacert",690304,40960),("CONFIG",731264,131072),
("APP",862336,1228800),("MSLIB",2091136,614400),("cusdata",2705536,2662400),
("APPCACHE",5367936,409600),("oad",5777536,1187840)]
out=open('/tmp/part_hashes.txt','w')
for name,sec,nsec in parts:
    D.seek(sec*512); h=hashlib.md5(); left=nsec*512
    while left:
        b=D.read(min(left,1<<22)); h.update(b); left-=len(b)
    out.write(f"{name}\t{nsec*512}\t{h.hexdigest()}\n"); out.flush()
    print(name, h.hexdigest(), flush=True)
