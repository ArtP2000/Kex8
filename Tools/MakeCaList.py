# Builds trusted-ca-list.pem, the trusted roots of Schannex, from the root store
# of Mozilla (certdata.txt of NSS). Python 3 and nothing else.
#
#   python MakeCaList.py [<certdata.txt>] [<output file>]
#
# Without a certdata.txt it is downloaded from the release branch of Firefox. The
# output goes to "Prebuilt DLLs\trusted-ca-list.pem".
#
# A certificate is taken if Mozilla trusts it as an issuer of certificates for
# servers, which is the only use TLS clients have for it.

import base64
import datetime
import hashlib
import os
import re
import sys
import urllib.request

URL = 'https://raw.githubusercontent.com/mozilla-firefox/firefox/refs/heads/release/security/nss/lib/ckfw/builtins/certdata.txt'
OUTPUT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'Prebuilt DLLs', 'trusted-ca-list.pem')


def parse_objects(text):
    # Objects are runs of "CKA_x TYPE value" lines. MULTILINE_OCTAL values end at END.
    objects = []
    current = None
    lines = iter(text.splitlines())

    for line in lines:
        line = line.strip()

        if not line or line.startswith('#') or line.startswith('BEGINDATA'):
            continue

        parts = line.split(None, 2)

        if parts[0] == 'CKA_CLASS':
            current = {}
            objects.append(current)

        if current is None or len(parts) < 2 or not parts[0].startswith('CK'):
            continue

        if parts[1] == 'MULTILINE_OCTAL':
            data = bytearray()

            for value in lines:
                value = value.strip()

                if value == 'END':
                    break

                data += bytes(int(octal, 8) for octal in re.findall(r'\\([0-7]{3})', value))

            current[parts[0]] = bytes(data)
        else:
            current[parts[0]] = parts[2] if len(parts) > 2 else parts[1]

    return objects


def main():
    source = sys.argv[1] if len(sys.argv) > 1 else None
    output = sys.argv[2] if len(sys.argv) > 2 else OUTPUT

    if source:
        with open(source, 'rb') as file:
            raw = file.read()
        origin = os.path.basename(source)
    else:
        with urllib.request.urlopen(URL, timeout=120) as response:
            raw = response.read()
        origin = URL

    objects = parse_objects(raw.decode('utf-8'))
    certificates = [o for o in objects if o.get('CKA_CLASS') == 'CKO_CERTIFICATE' and 'CKA_VALUE' in o]
    trusted = set()

    for entry in objects:
        if entry.get('CKA_CLASS') == 'CKO_NSS_TRUST' and entry.get('CKA_TRUST_SERVER_AUTH') == 'CKT_NSS_TRUSTED_DELEGATOR':
            trusted.add((entry['CKA_ISSUER'], entry['CKA_SERIAL_NUMBER']))

    chosen = [c for c in certificates if (c['CKA_ISSUER'], c['CKA_SERIAL_NUMBER']) in trusted]

    # A truncated download must not become a short list of roots.
    if len(chosen) < 50:
        sys.exit('Only %d certificates were found, which cannot be right.' % len(chosen))

    today = datetime.datetime.now(datetime.timezone.utc).strftime('%Y-%m-%d')
    out = [
        '# The trusted roots of Schannex in Kex8. Made by Tools\\MakeCaList.py on %s.' % today,
        '#',
        '# Root certificates of the Mozilla root store which are trusted for servers.',
        '# Source: %s' % origin,
        '# SHA-256 of the source: %s' % hashlib.sha256(raw).hexdigest(),
        '# The source is covered by the Mozilla Public License 2.0.',
        '',
    ]

    for certificate in chosen:
        label = certificate['CKA_LABEL'].strip('"')
        body = base64.b64encode(certificate['CKA_VALUE']).decode('ascii')
        out.append('# ' + label)
        out.append('-----BEGIN CERTIFICATE-----')
        out.extend(body[i:i + 64] for i in range(0, len(body), 64))
        out.append('-----END CERTIFICATE-----')
        out.append('')

    with open(output, 'w', encoding='utf-8', newline='\n') as file:
        file.write('\n'.join(out))

    print('%d certificates of %d written to %s' % (len(chosen), len(certificates), output))


if __name__ == '__main__':
    main()
