# -*- coding: utf-8 -*-
"""提交 FoloToy 社区玩法 2210（tama-passport）的更新。

文本与图片以发布包里的副本为准：
C:\\Users\\<user>\\Desktop\\dsh sth\\aip-tama\\release\\aip-tama-v1.1.4\\

    python tools\\community_submit.py --preview   # 只打印字段与哈希，不联网
    python tools\\community_submit.py             # submit --project-id 2210 --auto

授权走官方一次性 update_once 码（projectId 必须是 2210），凭据文件在仓库外：
C:\\Users\\<user>\\.folotoy-publisher
"""
import hashlib
import json
import os
import subprocess
import sys

PY = r'<workstation>\py311\python.exe'
SCRIPT = r'<workstation>\.dsh\skills\folotoy-ai-passport-publisher\scripts\publisher.py'
URL = 'https://ai-passport.folotoy.cn'
CONFIG = r'<workstation>\.folotoy-publisher'

PROJECT_ID = '2210'
RELEASE = r'<workstation>\Desktop\dsh sth\aip-tama\release\aip-tama-v1.1.4'
COMM = os.path.join(RELEASE, 'docs', 'community')
COVER_DIR = os.path.join(RELEASE, 'docs', 'cover')

TITLE_ZH = '拓麻歌子七合一'
TITLE_EN = 'Tamagotchi: Seven in One'
FIRMWARE = os.path.join(RELEASE, 'tama-passport-V1.1.4.bin')
COVER = os.path.join(COVER_DIR, 'cover.png')
IMAGES = [os.path.join(COVER_DIR, f'gallery-{i}.png') for i in range(1, 5)]
TAGS = []  # 分类与标签由服务端自动判断，不手工指定


def read(name):
    with open(os.path.join(COMM, name), encoding='utf-8') as fh:
        return fh.read().strip()


def sha256(path):
    h = hashlib.sha256()
    with open(path, 'rb') as fh:
        for chunk in iter(lambda: fh.read(1 << 20), b''):
            h.update(chunk)
    return h.hexdigest()


def build_argv():
    argv = [
        PY, SCRIPT, 'submit',
        '--project-id', PROJECT_ID,
        '--title-zh', TITLE_ZH,
        '--title-en', TITLE_EN,
        '--description-zh', read('description-zh.md'),
        '--description-en', read('description-en.md'),
        '--instructions-zh-file', os.path.join(COMM, 'instructions-zh.md'),
        '--instructions-en-file', os.path.join(COMM, 'instructions-en.md'),
        '--changelog-zh-file', os.path.join(COMM, 'changelog-zh.md'),
        '--changelog-en-file', os.path.join(COMM, 'changelog-en.md'),
        '--cover', COVER,
        '--firmware', FIRMWARE,
        '--category', 'games',
        '--auto',
    ]
    for img in IMAGES:
        argv += ['--image', img]
    for tag in TAGS:
        argv += ['--tag', tag]
    return argv


def preview():
    fields = {
        'projectId': PROJECT_ID,
        'titleZh': TITLE_ZH,
        'titleEn': TITLE_EN,
        'category': 'games',
        'tags': TAGS,
        'firmware': {'path': FIRMWARE, 'size': os.path.getsize(FIRMWARE),
                     'sha256': sha256(FIRMWARE)},
        'cover': {'path': COVER, 'size': os.path.getsize(COVER),
                  'sha256': sha256(COVER)},
        'images': [],
        'texts': {},
    }
    for img in IMAGES:
        fields['images'].append({'path': img, 'size': os.path.getsize(img),
                                 'sha256': sha256(img)})
    for name in ('description-zh.md', 'description-en.md', 'instructions-zh.md',
                 'instructions-en.md', 'changelog-zh.md', 'changelog-en.md'):
        text = read(name)
        fields['texts'][name] = {'chars': len(text), 'sha256': sha256(os.path.join(COMM, name)),
                                 'head': text.splitlines()[0]}
    print(json.dumps(fields, ensure_ascii=False, indent=2))


def main():
    if '--preview' in sys.argv:
        preview()
        return
    env = dict(os.environ)
    env['FOLOTOY_AI_PASSPORT_URL'] = URL
    env['FOLOTOY_PUBLISHER_CONFIG'] = CONFIG
    env.setdefault('PYTHONIOENCODING', 'utf-8')
    argv = build_argv()
    print('running:', ' '.join(a if len(a) < 60 else a[:57] + '...' for a in argv[2:]))
    raise SystemExit(subprocess.run(argv, env=env).returncode)


if __name__ == '__main__':
    main()

