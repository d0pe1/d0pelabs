from pathlib import Path
src=Path('engine.js').read_text()
assert '</script>' not in src
Path('SUBMARINICON.html').write_text(Path('panel.html').read_text().replace('/*CORE*/',src))
