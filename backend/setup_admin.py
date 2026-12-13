"""Legacy offline credential setup for fixed root-local storage; owner links preferred."""
import argparse
import json
import os
from pathlib import Path
import secrets
if __name__ == "__main__":
    from hashlib import sha256 as _source_sha256
    from pathlib import Path as _SourcePath
    _source_root = _SourcePath(__file__).resolve().parent
    _source_bootstrap = _source_root / 'source_bootstrap.py'
    if _source_bootstrap.is_symlink():
        raise RuntimeError('Invalid Meshable source bootstrap')
    _source_raw = _source_bootstrap.read_bytes()
    _source_namespace = {'__name__': '_meshable_source_bootstrap'}
    exec(compile(_source_raw, str(_source_bootstrap), 'exec', dont_inherit=True), _source_namespace)
    _source_namespace['install'](_source_root, _source_sha256(_source_raw).hexdigest())
from app.interfaces.admin import candidate_root, PRIVATE_DIRECTORY, verifier


def create(directory, password_file):
    directory=Path(directory).resolve(); password_file=Path(password_file).resolve()
    if directory != candidate_root() / PRIVATE_DIRECTORY or password_file.is_relative_to(candidate_root()):
        raise ValueError('Use the fixed root-local private directory; keep the legacy password on the offline owner computer')
    if password_file.exists() or directory.exists():
        raise ValueError('Choose new paths; never overwrite credentials')
    directory.mkdir(mode=0o700)
    value=secrets.token_urlsafe(36); salt=secrets.token_bytes(16)
    def exclusive(p, data):
        with os.fdopen(os.open(p,os.O_WRONLY|os.O_CREAT|os.O_EXCL,0o600),'w') as stream: stream.write(data)
    exclusive(directory/'admin.json',json.dumps({'schema':1,'salt':salt.hex(),'verifier':verifier(value,salt)},indent=2)+'\n')
    exclusive(password_file,'Meshable private admin\nUsername: admin\nPassword: '+value+'\nKeep offline; never upload this password file.\n')

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('private_directory'); parser.add_argument('password_file')
    args=parser.parse_args(); create(args.private_directory,args.password_file)
    print('Created private verifier and separate password file. Use only root-local meshable-private/; no external directory override.')
