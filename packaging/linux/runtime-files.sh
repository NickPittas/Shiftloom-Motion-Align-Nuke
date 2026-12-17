# Canonical runtime stream for both release packaging and installed-file checks.
runtime_files() {
    LC_ALL=C tar -C "$1" --sort=name --format=gnu --owner=0 --group=0 --numeric-owner \
        --mtime=@0 --mode='u+rwX,go-rwx' --exclude=__pycache__ --exclude='*.pyc' \
        --exclude='*/venv/bin' --exclude='*/venv/pyvenv.cfg' -cf - \
        cpython runtime/models/motion-align-face runtime/models/motion-align-pose runtime/python/motion-align-face runtime/python/rife runtime/python/vfi
}
