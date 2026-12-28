# Plans names for the child objects of OMMultiTrinket (the base of the *Answer trinkets, RCharacter, ...).
# OMMultiTrinket keeps a list of children at +0x100; OMMultiTrinket::getChildById(this, id) returns one.
# Script handlers such as RGraphicTextAnswer::set_textWrap call a helper that fetches a child (an RText
# or an OMAnimation) and calls one of its methods. This writes
#   notes\classes\child_methods.plan.tsv  (address, class, name, evidence) for scripts\ApplyMethodNames.java
#   notes\classes\child_fields.plan.tsv   (struct, offset, name, evidence) for scripts\ApplyFieldNames.java
# The child-side names were checked by hand against RText's and OMAnimation's own script handlers
# (see README, "Child objects"); the container helpers are named after the script property they serve.
param(
  [string]$C = "$PSScriptRoot\..\output\5THAD32.EXE\5THAD32.EXE.c",
  [string]$Skipped = "$PSScriptRoot\..\notes\classes\field_names.skipped.txt",
  [string]$OutDir = "$PSScriptRoot\..\notes\classes"
)
$ErrorActionPreference = 'Stop'
$C = (Resolve-Path $C).Path; $OutDir = (Resolve-Path $OutDir).Path
$text = [IO.File]::ReadAllText($C)
$fns = @{}
$ms = [regex]::Matches($text, '(?m)^// ---- (\S+) @ ([0-9a-f]{8})(.*)$')
for ($i = 0; $i -lt $ms.Count; $i++) {
  $s = $ms[$i].Index; $e = if ($i + 1 -lt $ms.Count) { $ms[$i+1].Index } else { $text.Length }
  $fns[$ms[$i].Groups[2].Value] = $text.Substring($s, $e - $s)
}

# Child-side methods, confirmed against the child class's own handlers.
$methods = [System.Collections.Generic.List[string]]::new()
$methods.Add("address`tclass`tname`tevidence")
@(
  @('00421a70','OMMultiTrinket','getChildById','walks the child list at +0x100 and returns the object of the entry whose id (+0xc) matches'),
  @('00497110','RText','getColorIndex','returns +0xf8, read by RText::get_colorIndex; called on child 3 by get_textColorIndex'),
  @('00497120','RText','getFont','returns +0xe8, the font object whose virtuals give ascent, descent and leading'),
  @('00497140','RText','getText','returns +0xe0, the string RText::get_textWidth measures'),
  @('00497150','RText','getWrap','returns +0xdc; called on the text child by get_textWrap, get_text1Wrap, get_text2Wrap'),
  @('00497160','RText','getCenter','returns +0xd4, read by RText::get_center; called on the text child by get_textIsCentering'),
  @('00497180','RText','setColorIndex','stores +0xf8 and redraws; called by RText::set_colorIndex'),
  @('004971a0','RText','setCenter','stores +0xd4 and re-lays out; called by RText::set_center'),
  @('00497380','RText','setWrap','stores +0xdc and redraws; called on the text child by set_textWrap'),
  @('0048b4d0','OMAnimation','getFrame','called by OMAnimation::get_frame and on the graphic child by get_graphicFrameNumber'),
  @('0048b450','OMAnimation','setFrame','virtual slot 88 (+0x160), called by OMAnimation::set_frame and on the graphic child by set_graphicFrameNumber')
) | % { $methods.Add($_ -join "`t") }

# Container-side helpers, named after the script property of the handler that calls them.
$n = 0
foreach ($l in Get-Content $Skipped) {
  if ($l -notmatch '^([0-9a-f]{8}) (\w+)::(get|set)_(\w+) helper ([0-9a-f]{8})') { continue }
  $handlerAddr, $cls, $verb, $prop, $helper = $Matches[1..5]
  $body = $fns[$helper]
  if (-not $body) { continue }
  $ids = ([regex]::Matches($body, 'uses_get_field_0xc(?:_2)?\((?:this|param_1),(\d+)') | % { $_.Groups[1].Value } | Select-Object -Unique) -join ','
  $name = $verb + $prop.Substring(0,1).ToUpper() + $prop.Substring(1)
  $ev = "helper of script property $prop ($cls::${verb}_$prop @ $handlerAddr)" + $(if ($ids) { "; child id $ids" } else { '' })
  $methods.Add("$helper`t$cls`t$name`t$ev"); $n++
}
[IO.File]::WriteAllLines("$OutDir\child_methods.plan.tsv", $methods)

$fields = @(
  "struct`toffset`tname`tevidence",
  "RText`t0xdc`twrap`tstored by RText::setWrap, the text child's wrap flag (script textWrap, text1Wrap, text2Wrap)",
  "RText`t0xe0`ttext`tthe string RText::get_textWidth measures and the draw code prints",
  "RText`t0xe8`tfont`tfont object; its virtuals +4/+8/+0xc give fontAscent, fontDescent, fontLeading",
  "OMMultiTrinket`t0x100`tchildren`thead of the child list walked by OMMultiTrinket::getChildById (node: [0] entry, [2] next)",
  "Class_004c8e70`t0xc`tchildId`tchild-list entry: the id OMMultiTrinket::getChildById compares",
  "Class_004c8e70`t0x10`tresourceId`tchild-list entry: resource loaded on first use when object is 0 (-1 when built from an object)",
  "Class_004c8e70`t0x14`tobject`tchild-list entry: the child object getChildById returns"
)
[IO.File]::WriteAllLines("$OutDir\child_fields.plan.tsv", $fields)
"methods: $($methods.Count - 1) ($n container helpers); fields: $($fields.Count - 1)"
