"""Builds cacert.pem: the few root certificates PSPReader needs, taken
from a Mozilla CA bundle (default: certifi's). Parsing every root on each
request is slow on the PSP, so only these are kept:
  Amazon Root CA 1-4, Starfield Services Root G2: api.zotero.org and
  Zotero's file storage (Amazon S3).
  ISRG Root X1/X2: Let's Encrypt, used by many WebDAV servers.
Usage: python tools/make_cacert.py [bundle.pem] [out.pem]"""
import re
import sys

KEEP = ["Amazon Root CA 1", "Amazon Root CA 2", "Amazon Root CA 3",
        "Amazon Root CA 4",
        "Starfield Services Root Certificate Authority - G2",
        "ISRG Root X1", "ISRG Root X2"]


def main():
    if len(sys.argv) > 1:
        src = sys.argv[1]
    else:
        import certifi
        src = certifi.where()
    out = sys.argv[2] if len(sys.argv) > 2 else "cacert.pem"
    text = open(src, encoding="ascii").read()
    blocks = re.findall(r"# Label: \"([^\"]+)\".*?(-----BEGIN CERTIFICATE-----"
                        r".*?-----END CERTIFICATE-----)", text, re.S)
    found = {label: pem for label, pem in blocks if label in KEEP}
    missing = [k for k in KEEP if k not in found]
    if missing:
        sys.exit("missing from bundle: " + ", ".join(missing))
    with open(out, "w", encoding="ascii", newline="\n") as f:
        f.write("# Root certificates for PSPReader (from the Mozilla CA "
                "bundle via certifi).\n# Rebuild with tools/make_cacert.py.\n")
        for k in KEEP:
            f.write(f"\n# {k}\n{found[k]}\n")
    print(out, len(KEEP), "roots")


if __name__ == "__main__":
    main()
