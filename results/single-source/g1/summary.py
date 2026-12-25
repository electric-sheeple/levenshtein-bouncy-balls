"""Write paired G1 effects as TSV. Run from the repository root."""
import csv
from math import sqrt
from pathlib import Path
import sys

here = Path(__file__).resolve().parent
sys.path.insert(0, str(here.parents[2] / 'bench/scan'))
from load import load


def comparisons(study, db):
    # A matched batch on these scans contains all settings plus its own control.
    query = '''
      SELECT system,m.backend,input,transform,process,status,control,median_us,code_sha256,
             lev_cpu_packs,lev_cpu_texts,lev_cpu_sort_short,lev_gpu_order,lev_gpu_pairing,
             lev_gpu_delay,lev_gpu_padding
      FROM medians m JOIN configs USING (config_id)
      JOIN builds USING (config_id,batch,executable_sha256) ORDER BY 1,2,3,4,5'''
    groups = {}
    for host, mode, name, label, p, status, ctrl, us, code, *settings in db.execute(query):
        key = host, mode, name, label
        group = groups.setdefault(key, {})
        k = tuple(settings[3:] if mode == 'cuda' else settings[:3])
        group[p, k, ctrl] = us, code, status

    for key, group in groups.items():
        host, mode, name, label = key
        for p, k, ctrl in group:
            if p != 1 or ctrl:
                continue
            if study == 'cpu':
                alternatives = [('packs', 0, 0, 1), ('texts', 1, 'auto', '0'), ('sort', 2, 'OFF', 'ON')]
            else:
                alternatives = [('pairing', 1, 'equal_stride', 'off'), ('delay', 2, 1, 2)]
            for axis, pos, a, b in alternatives:
                other = (*k[:pos], b, *k[pos+1:])
                if k[pos] != a or (1, other, 0) not in group:
                    continue
                context = ','.join(str(x) for i, x in enumerate(k) if i != pos)
                changes, controls = [], []
                for rep in (1, 2):
                    base, = (c for r, c, duplicate in group if duplicate and r == rep)
                    controls.append(group[rep, base, 1][0] / group[rep, base, 0][0])
                    changes.append(group[rep, other, 0][0] / group[rep, k, 0][0])
                ratios = [sqrt(changes[0] * changes[1]), *changes, *controls]
                yield [study, *key, axis, context, int(group[1, k, 0][1] == group[1, other, 0][1]),
                       *(f'{100*(x-1):.3f}' for x in ratios), ','.join(sorted({v[2] for v in group.values()}))]


if __name__ == '__main__':
    out = csv.writer(sys.stdout, delimiter='\t', lineterminator='\n')
    out.writerow('study system backend input transform axis context same_code pct p1_pct p2_pct ctrl1_pct ctrl2_pct status'.split())
    for study in ('cpu', 'gpu', 'binding'):
        folder = here / study
        db = load(folder, sorted(d for d in folder.glob('*-*') if d.is_dir()))
        out.writerows(comparisons(study, db))
        db.close()
