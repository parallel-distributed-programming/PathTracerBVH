#!/usr/bin/env python3
"""Compare serial/OpenMP renderer outputs and validate the new BVH CLI."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--repo', type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument('--output-dir', type=Path, required=True)
    parser.add_argument('--reference-exe', type=Path)
    args = parser.parse_args()
    repo, out = args.repo.resolve(), args.output_dir.resolve()
    out.mkdir(parents=True, exist_ok=True)
    results = []
    for scene, detail in [(0, 3), (1, 5), (2, 3)]:
        configs = [('serial', repo / 'pt', 1, [])]
        if args.reference_exe:
            configs.insert(0, ('original', args.reference_exe.resolve(), 1, []))
        configs += [('omp_t{}_c{}'.format(t, c), repo / 'pt_omp', t, ['-b', 'omp', '-c', str(c)])
                    for t in (1, 4, 8) for c in (32, 2048)]
        configs += [('omp_serial_builder', repo / 'pt_omp', 4, ['-b', 'serial'])]
        expected = None
        for name, exe, threads, extra in configs:
            output = out / ('scene{}_{}.ppm'.format(scene, name))
            command = [str(exe), '-S', str(scene), '-D', str(detail), '-w', '32', '-h', '32',
                       '-s', '16', '-o', str(output)] + extra
            env = dict(os.environ, OMP_NUM_THREADS=str(threads), OMP_DYNAMIC='false',
                       OMP_SCHEDULE='dynamic,1')
            process = subprocess.run(command, check=True, text=True, capture_output=True, env=env)
            (out / ('scene{}_{}.log'.format(scene, name))).write_text(process.stdout + process.stderr)
            image_hash = hashlib.sha256(output.read_bytes()).hexdigest()
            checksum = re.search(r'checksum = (\w+)', process.stdout).group(1)
            rays = int(re.search(r'rays=(\d+)', process.stdout).group(1))
            actual = (image_hash, checksum, rays)
            if expected is None:
                expected = actual
            if actual != expected:
                raise RuntimeError('render differs: scene={} config={}'.format(scene, name))
            if scene == 2 and float(re.search(r'max \|pixel - 1\| = ([\deE.+-]+)', process.stdout).group(1)) != 0:
                raise RuntimeError('furnace failed')
            if name != 'original':
                timing = re.search(r'scene_generation ([\d.]+) s, bvh_build ([\d.]+) s', process.stdout)
                if not timing or any(float(v) < 0 for v in timing.groups()):
                    raise RuntimeError('missing or invalid separated build timing')
            results.append(dict(scene=scene, detail=detail, configuration=name,
                                image_sha256=image_hash, checksum=checksum, rays=rays, status='PASS'))
        print('PASS scene', scene, 'configurations', len(configs), 'checksum', expected[1])
    invalid = [['-b', 'omp'], ['-b', 'unknown'], ['-c', '0'], ['-c', '-1'], ['-c', 'abc'], ['-c', '2147483648']]
    for options in invalid:
        result = subprocess.run([str(repo / 'pt')] + options, text=True, capture_output=True)
        if result.returncode == 0:
            raise RuntimeError('invalid CLI accepted: ' + repr(options))
    summary = dict(status='PASS', render_configurations=len(results), invalid_cli_cases=len(invalid),
                   reference_exe=str(args.reference_exe) if args.reference_exe else None, results=results)
    (out / 'summary.json').write_text(json.dumps(summary, indent=2) + '\n')
    print('PASS', len(results), 'renders;', len(invalid), 'invalid CLI cases')


if __name__ == '__main__':
    main()
