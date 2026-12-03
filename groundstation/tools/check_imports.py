"""静态检查：所有包内 import 是否能解析到真实模块（不需要装 Qt/pyserial）.

做法：用 ast 解析每个 .py 的相对导入，换算成绝对模块名，再检查对应文件是否存在。
能在没装 GUI 依赖的机器上抓出 “from .. 写成 from .” 这类一运行就崩的错误。
"""

import ast
import os
import sys

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))
PKG = 'app'


def module_file(mod: str):
    base = os.path.join(ROOT, *mod.split('.'))
    for cand in (base + '.py', os.path.join(base, '__init__.py')):
        if os.path.isfile(cand):
            return cand
    return None


def main() -> int:
    problems = []
    checked = 0
    for dirpath, _dirnames, filenames in os.walk(os.path.join(ROOT, PKG)):
        for name in filenames:
            if not name.endswith('.py'):
                continue
            path = os.path.join(dirpath, name)
            rel = os.path.relpath(path, ROOT)
            pkg_parts = rel.split(os.sep)[:-1]
            tree = ast.parse(open(path, encoding='utf-8').read(), path)
            for node in ast.walk(tree):
                if not isinstance(node, ast.ImportFrom):
                    continue
                if node.level == 0:
                    if node.module and node.module.split('.')[0] in ('app',):
                        target = node.module
                    else:
                        continue
                else:
                    base = pkg_parts[:len(pkg_parts) - (node.level - 1)]
                    target = '.'.join(base + ([node.module] if node.module else []))
                checked += 1
                if module_file(target) is None:
                    problems.append('%s:%d  %s -> %s 解析失败'
                                    % (rel, node.lineno, ast.unparse(node).strip(), target))
                for alias in node.names:
                    sub = target + '.' + alias.name
                    if module_file(sub) is None and module_file(target) is not None:
                        # 可能是从包里导入的符号，检查目标模块里是否有同名定义
                        src = open(module_file(target), encoding='utf-8').read()
                        if alias.name not in src:
                            problems.append('%s:%d  %s 里找不到符号 %s'
                                            % (rel, node.lineno, target, alias.name))

    if problems:
        print('\n'.join(problems))
        print('\n%d 个问题' % len(problems))
        return 1
    print('全部包内导入解析正常（共检查 %d 条）' % checked)
    return 0


if __name__ == '__main__':
    sys.exit(main())
