"""Owner-invoked fixed live deployment verification; no arguments or writes."""
import sys
from pathlib import Path


def main():
    if len(sys.argv)!=1:
        print('Unexpected arguments')
        return 2
    sys.dont_write_bytecode=True
    sys.path.insert(0,str(Path(__file__).resolve().parent))
    import runpy
    script=Path(__file__).resolve().with_name('verify_deployment.py')
    sys.argv=[str(script),'--url','https://meshable.org']
    runpy.run_path(str(script),run_name='__main__')
    return 0


if __name__=='__main__':
    raise SystemExit(main())
