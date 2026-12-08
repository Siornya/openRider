"""Read named cursor annotations in the UE test fixture independently of clangd."""
import re
from dataclasses import dataclass
from pathlib import Path


@dataclass(frozen=True)
class MarkedMember:
	path: Path
	source: str
	start: int
	end: int

	@property
	def cursor(self):
		prefix = self.source[:self.start]
		line_text = prefix.rsplit("\n", 1)[-1]
		return dict(file=str(self.path), line=prefix.count("\n") + 1,
			column=len(line_text.encode("utf-16-le")) // 2 + 1)

	@property
	def location(self):
		cursor = self.cursor
		start = dict(line=cursor["line"] - 1, character=cursor["column"] - 1)
		length = len(self.source[self.start:self.end].encode("utf-16-le")) // 2
		end = dict(line=start["line"], character=start["character"] + length)
		return {"uri": self.path.as_uri(), "range": {"start": start, "end": end}}


def marked_member(path, role, source=None):
	"""The fixture places /* @role */ immediately after the intended identifier."""
	path = path.resolve()
	if source is None:
		source = path.read_text(encoding="utf-8")
	annotation = r"/\*\s*@" + re.escape(role) + r"\s*\*/"
	markers = list(re.finditer(annotation, source))
	if len(markers) != 1:
		raise ValueError(f"{path}: expected one @{role} marker, found {len(markers)}")
	token = re.search(r"\b([a-zA-Z_]\w*)\s*\Z", source[:markers[0].start()])
	if token is None:
		raise ValueError(f"{path}: @{role} must follow a fixture identifier")
	return MarkedMember(path, source, *token.span(1))
