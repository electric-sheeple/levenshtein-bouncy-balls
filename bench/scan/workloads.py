"""Fresh independent lowercase lists, separate from the published benchmark.

python3 bench/scan/workloads.py --split train build/i-train

Generate holdout only after selecting policies. IDs and file hashes are public
commitments, not secret test data. Never use a prefix of one list for another.
The driver's additional 'letters' transform is not an independent seed.
"""
import argparse
from hashlib import sha256
from itertools import count
from pathlib import Path
from struct import iter_unpack

# E8 n256 empirical histogram at e378c0e, 256 words / 1491 bytes. Draw
# lengths with replacement; do not reuse E8 bytes or E8's ordering.
HISTOGRAM = (29, 48, 55, 39, 32, 23, 17, 7, 3, 2, 0, 0, 1)  # lengths 3..15
SHORT = bytes(n for n, freq in enumerate(HISTOGRAM, 3) for _ in range(freq))
SHAPES = {'short72': (72, 0), 'short256': (256, 0), 'short1024': (1024, 0), 'mixed72': (56, 16)}
PINS = {
    'train-short72-1': '6b94543e67f1031e4f5f28228240601e63531fa8215a5b633e4f158cbb88aefe',
    'train-short72-2': '54f2df5e39792f31a74523b575307cf2b53fdd3493088deb17d9e348aa648697',
    'train-short256-1': '76d0eb2d4581a8c42088475e4bc4237f71de186b888d1fc813f646e405e0412e',
    'train-short256-2': '5eed3ace3d0666edb27226d4e3ee320481567c16aa46bc2f27d5c2b99662503a',
    'train-short1024-1': '8f5590543a20d15ef8e9fa9b917f68befb17595eb2f90661c95b84b7feceb3d8',
    'train-short1024-2': '68986b5c266741fad07c88e49dd633d150d7121c8b12bc0a7ba16c687e48b544',
    'train-mixed72-1': '5aec4c34e3b9885eff24c0c3726c8e94d386ad21aa121c719e014055023bbe31',
    'train-mixed72-2': '757a2829bb7bb54b5fec4a98d8a293f381a7e4ed4de02d1f275432acd7edacbb',
    'holdout-short72-1': '066d78be438cd16ac49d23d3296527c1c31b461e910333e7e0df8e43dfdd7c66',
    'holdout-short72-2': 'c8fc026ef797756a764e8ddeaee0782e1a9c9b13ef27b97cc922089ecca01cc5',
    'holdout-short256-1': 'c2004240c6603876f0f05a40c6db59ad72117d04eaf6b9e41a750a67bd9d9c92',
    'holdout-short256-2': '8b11a2e6d4865d5789e4583b25f4fa89c642464efb3558c56f46247cea806e5b',
    'holdout-short1024-1': '02c394318489436c45a36bccd95e2a8c784bb560ed9eabadeaedab4bd997972b',
    'holdout-short1024-2': '96d4d4b971ccb669dd7d5eda360ef08a938784f45ad36538a286168a4928e6d4',
    'holdout-mixed72-1': 'a3a1e0a5d148dfc64a22a42a4f549b04f2abdf0d5f6b488a92c50db3df00482f',
    'holdout-mixed72-2': '981782c72a2e2e918fc0ca3a56a68c9877aac934924927876628220474eb53c5',
}


def sampler(key):
    """Unbiased draws from 16-bit big-endian words; no Python RNG version dependency."""
    def stream():
        for i in count():
            block = sha256(key.encode('ascii') + i.to_bytes(4, 'big')).digest()
            for value, in iter_unpack('>H', block):
                yield value

    values = stream()

    def below(n):
        while True:
            x = next(values)
            if x < 65536 - 65536 % n:
                return x % n

    return below


def generate(seed, shape):
    short, long = SHAPES[shape]
    draw = sampler(seed + '/lengths')
    letter = sampler(seed + '/letters')
    lengths = [SHORT[draw(256)] for _ in range(short)]
    if long:
        lengths.extend(65 + draw(750 - 65 + 1) for _ in range(long))
        for i in range(len(lengths) - 1, 0, -1):
            j = draw(i + 1)
            lengths[i], lengths[j] = lengths[j], lengths[i]
    # No filtering of runs, duplicates or similar words. Exactly one LF per word.
    return b''.join(bytes(97 + letter(26) for _ in range(n)) + b'\n' for n in lengths)


def write(split, out):
    if split not in ('train', 'holdout'):
        raise ValueError('choose train or holdout')
    out.mkdir(parents=True)
    records = ['split\tinput\tshape\tseed\tsha256']
    for shape in SHAPES:
        for rep in (1, 2):
            name = f'{split}-{shape}-{rep}'
            seed = 'lev-i1/' + name
            data = generate(seed, shape)
            digest = sha256(data).hexdigest()
            if digest != PINS[name]:
                raise ValueError(f'Unexpected bytes for {seed}')
            (out / f'{name}.txt').write_bytes(data)
            records.append('\t'.join((split, name, shape, seed, digest)))
    (out / 'inputs.tsv').write_bytes(('\n'.join(records) + '\n').encode('ascii'))


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--split', choices=['train', 'holdout'], required=True)
    parser.add_argument('out', type=Path, help='new directory')
    args = parser.parse_args()
    write(args.split, args.out)
