#!/usr/bin/env python3
"""Complete BOA 0.58b archive decoding using the reconstructed native model.

No original BOA executable, DOS runtime, Ghidra or Unicorn is used at decode time.
"""
import argparse,json,os,pathlib,struct,subprocess,tempfile,zlib
from boa_format import parse_archive
ROOT=pathlib.Path(__file__).resolve().parents[1]

def decode_archive(path,output=None,test=False):
    path=pathlib.Path(path)
    data=path.read_bytes();archive=parse_archive(data)
    members=archive['members']
    if output is not None:
        destination=pathlib.Path(output)
        if destination.exists():raise ValueError('output directory must not already exist')
        destination.parent.mkdir(parents=True,exist_ok=True)
        # Validate names before any native work or extraction. BOA DOS names use /.
        seen=set()
        for m in members:
            relative=pathlib.PurePosixPath(m.name.replace('\\','/'))
            if relative.is_absolute() or ':' in m.name or '..' in relative.parts or not relative.parts:
                raise ValueError(f'unsafe archive path: {m.name!r}')
            if str(relative).casefold() in seen:raise ValueError('duplicate output path')
            seen.add(str(relative).casefold())
    with tempfile.TemporaryDirectory(prefix='boa-decode-') as temp:
        temp=pathlib.Path(temp);job=temp/'job';decoded=temp/'decoded'
        with job.open('wb') as stream:
            stream.write(struct.pack('<III',0x31414f42,archive['memory_mb'],len(members)))
            for m in members:
                if m.original_size>0x7fffffff or m.packed_size>0x7fffffff:raise ValueError('member exceeds supported 32-bit size')
                stream.write(struct.pack('<IIIiiI',m.original_size,m.packed_size,m.method,*m.parameters,m.crc32))
                stream.write(data[m.payload_offset:m.payload_offset+m.packed_size])
        binary=ROOT/'native/boa-decoder'
        if not binary.exists():raise RuntimeError('build native/boa-decoder first; see native/README.md')
        process=subprocess.run([str(binary),'--batch',str(job),str(decoded)],capture_output=True)
        if process.returncode:raise ValueError('decode failed: '+process.stderr.decode(errors='replace').strip())
        # Native decoder already checks CRC; independently check chunks in Python.
        with decoded.open('rb') as stream:
            for m in members:
                remaining=m.original_size;crc=0
                while remaining:
                    chunk=stream.read(min(1<<20,remaining))
                    if not chunk:raise ValueError('short native output')
                    remaining-=len(chunk);crc=zlib.crc32(chunk,crc)
                if crc!=m.crc32:raise ValueError('CRC mismatch')
            if stream.read(1):raise ValueError('extra native output')
        if output is not None:
            # Publish only after every member has decoded and passed its CRC.
            with tempfile.TemporaryDirectory(prefix='.boa-stage-',dir=destination.parent) as staging:
                stage=pathlib.Path(staging)
                with decoded.open('rb') as stream:
                    for m in members:
                        target=stage/pathlib.PurePosixPath(m.name.replace('\\','/'))
                        if m.method==3:target.mkdir(parents=True,exist_ok=True);continue
                        target.parent.mkdir(parents=True,exist_ok=True)
                        with target.open('xb') as out:
                            remaining=m.original_size
                            while remaining:
                                chunk=stream.read(min(1<<20,remaining));out.write(chunk);remaining-=len(chunk)
                        os.utime(target,(m.timestamp,m.timestamp))
                if destination.exists():raise ValueError('output directory appeared during decoding')
                stage.rename(destination)
    return dict(archive=str(path),members=len(members),bytes=sum(m.original_size for m in members),crc_verified=True,solid=archive['solid'],trailing_bytes=archive['trailing_bytes'])

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('archive',type=pathlib.Path)
    mode=parser.add_mutually_exclusive_group(required=True)
    mode.add_argument('--test',action='store_true',help='decode and verify without extracting')
    mode.add_argument('--output',type=pathlib.Path,help='extract into a NEW directory')
    args=parser.parse_args()
    try:print(json.dumps(decode_archive(args.archive,args.output,args.test),indent=2))
    except (ValueError,RuntimeError,OSError) as exc:parser.exit(1,f'{exc}\n')
