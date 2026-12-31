import json
import sys


def main():
    a = [x for x in sys.argv[1:] if not x.startswith("--")]
    try:
        with open(a[0]) if a else sys.stdin as f:
            print(json.dumps(json.load(f), indent=4, sort_keys="--sort-keys" in sys.argv, ensure_ascii="--no-ensure-ascii" not in sys.argv))
    except ValueError as e:
        sys.exit(str(e))


if __name__ == "__main__":
    main()
