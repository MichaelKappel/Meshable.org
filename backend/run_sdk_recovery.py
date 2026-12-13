"""Fixed owner-invoked foreground recover-setup entry; no arguments or HTTP launcher."""
import sys
from pathlib import Path


def main():
    if len(sys.argv)!=1:
        print('{"state":"unexpected_arguments"}')
        return 2
    sys.dont_write_bytecode=True
    sys.path.insert(0,str(Path(__file__).resolve().parent))
    from run_hosted_native import main as run
    return run(['recover-setup'])


if __name__=='__main__':
    raise SystemExit(main())
