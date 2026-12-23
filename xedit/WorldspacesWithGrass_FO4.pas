unit WorldspacesWithGrass_FO4;

{
  Scans the active Fallout 4 load order in FO4Edit/xEdit for every exterior
  Worldspace (WRLD) that contains Landscape (LAND) records, computes populated
  cell grid bounds (minX..maxX, minY..maxY), and writes:
    - <My Documents>\My Games\Fallout4\F4SE\GrassWorldspaces.txt
    - <My Documents>\My Games\Fallout4\F4SE\GrassWorldspaces-Manifest.json
  Run on ANY plugin (Apply Script -> WorldspacesWithGrass_FO4); Finalize scans
  the full loaded order once using winning WRLD overrides.
}

var
  slSeenWRLD: TStringList;
  slOutTxt: TStringList;
  slOutJson: TStringList;
  slComma: TStringList;
  outDir: string;

function JsonEscape(const s: string): string;
begin
  Result := StringReplace(s, '\', '\\', [rfReplaceAll]);
  Result := StringReplace(Result, '"', '\"', [rfReplaceAll]);
end;

function DetectF4seDir: string;
var
  envDocs, userProf, cand: string;
begin
  envDocs := GetEnvironmentVariable('F4_DOCS_DIR');
  if envDocs <> '' then begin
    cand := IncludeTrailingPathDelimiter(envDocs) + 'My Games\Fallout4\F4SE\';
    if DirectoryExists(cand) or ForceDirectories(cand) then begin
      Result := cand;
      Exit;
    end;
  end;

  userProf := GetEnvironmentVariable('USERPROFILE');
  if userProf <> '' then begin
    // Standard Documents location
    cand := IncludeTrailingPathDelimiter(userProf) + 'Documents\My Games\Fallout4\F4SE\';
    if DirectoryExists(cand) then begin
      Result := cand;
      Exit;
    end;
    // OneDrive-redirected Documents location
    cand := IncludeTrailingPathDelimiter(userProf) + 'OneDrive\Documents\My Games\Fallout4\F4SE\';
    if DirectoryExists(cand) then begin
      Result := cand;
      Exit;
    end;
    // Create standard Documents\My Games\Fallout4\F4SE if neither exists yet
    cand := IncludeTrailingPathDelimiter(userProf) + 'Documents\My Games\Fallout4\F4SE\';
    if ForceDirectories(cand) then begin
      Result := cand;
      Exit;
    end;
  end;

  // Last-resort fallback next to xEdit scripts folder
  Result := IncludeTrailingPathDelimiter(wbScriptsPath);
end;

function Initialize: integer;
begin
  Result := 0;
  slSeenWRLD := TStringList.Create;
  slSeenWRLD.Sorted := True;
  slSeenWRLD.Duplicates := dupIgnore;

  slOutTxt := TStringList.Create;
  slOutJson := TStringList.Create;
  slComma := TStringList.Create;

  outDir := DetectF4seDir;
  if not DirectoryExists(outDir) then
    ForceDirectories(outDir);
  AddMessage('WorldspacesWithGrass_FO4 output dir: ' + outDir);
end;

function Process(e: IInterface): integer;
begin
  Result := 0;
  // All scanning happens once in Finalize across the entire load order.
end;

function CellHasLand(cellRec: IInterface): boolean;
var
  cg, tmpGroup, child: IInterface;
  i: integer;
begin
  Result := False;
  cg := ChildGroup(cellRec);
  if not Assigned(cg) then
    Exit;

  // FO4Edit puts LAND inside the Temporary child group (type 9) of CELL
  tmpGroup := FindChildGroup(cg, 9, cellRec);
  if Assigned(tmpGroup) then begin
    for i := 0 to ElementCount(tmpGroup) - 1 do begin
      child := ElementByIndex(tmpGroup, i);
      if Signature(child) = 'LAND' then begin
        Result := True;
        Exit;
      end;
    end;
  end;

  // Fallback: direct scan of ChildGroup entries
  for i := 0 to ElementCount(cg) - 1 do begin
    child := ElementByIndex(cg, i);
    if Signature(child) = 'LAND' then begin
      Result := True;
      Exit;
    end;
  end;
end;

procedure ScanWorldChildGroup(
  grp: IInterface;
  var extCells, landCells: integer;
  var hasBounds: boolean;
  var minX, maxX, minY, maxY: integer
);
var
  i, cx, cy: integer;
  el: IInterface;
  sig: string;
begin
  if not Assigned(grp) then
    Exit;

  for i := 0 to ElementCount(grp) - 1 do begin
    el := ElementByIndex(grp, i);
    sig := Signature(el);
    if sig = 'GRUP' then begin
      ScanWorldChildGroup(el, extCells, landCells, hasBounds, minX, maxX, minY, maxY);
    end else if sig = 'CELL' then begin
      // Skip persistent cell (bit 10 / 0x0400 in DATA or no XCLC)
      if not ElementExists(el, 'XCLC') then
        Continue;
      cx := GetElementNativeValues(el, 'XCLC\X');
      cy := GetElementNativeValues(el, 'XCLC\Y');
      Inc(extCells);
      if CellHasLand(el) then begin
        Inc(landCells);
        if not hasBounds then begin
          minX := cx; maxX := cx;
          minY := cy; maxY := cy;
          hasBounds := True;
        end else begin
          if cx < minX then minX := cx;
          if cx > maxX then maxX := cx;
          if cy < minY then minY := cy;
          if cy > maxY then maxY := cy;
        end;
      end;
    end;
  end;
end;

function Finalize: integer;
var
  fIdx, wIdx, oIdx, ovCount: integer;
  f, wrldGrp, wrldRec, masterRec, ovRec, cg: IInterface;
  edid, fidStr, winFile: string;
  extCells, landCells, minX, maxX, minY, maxY: integer;
  hasBounds, firstJson: boolean;
  foundCount: integer;
begin
  Result := 0;
  foundCount := 0;
  firstJson := True;

  slOutTxt.Add('; WorldspacesWithGrass_FO4 output (LAND-bearing exterior worldspaces)');
  slOutJson.Add('[');

  for fIdx := 0 to FileCount - 1 do begin
    f := FileByIndex(fIdx);
    if not HasGroup(f, 'WRLD') then
      Continue;
    wrldGrp := GroupBySignature(f, 'WRLD');
    for wIdx := 0 to ElementCount(wrldGrp) - 1 do begin
      wrldRec := ElementByIndex(wrldGrp, wIdx);
      if Signature(wrldRec) <> 'WRLD' then
        Continue;

      masterRec := MasterOrSelf(wrldRec);
      fidStr := IntToHex(GetLoadOrderFormID(masterRec), 8);
      if slSeenWRLD.IndexOf(fidStr) >= 0 then
        Continue;
      slSeenWRLD.Add(fidStr);

      edid := EditorID(WinningOverride(masterRec));
      if edid = '' then
        edid := EditorID(masterRec);
      if edid = '' then
        Continue;

      extCells := 0;
      landCells := 0;
      minX := 0; maxX := 0; minY := 0; maxY := 0;
      hasBounds := False;

      // Scan master's own cell child group + all override plugins' cell child groups
      cg := ChildGroup(masterRec);
      if Assigned(cg) then
        ScanWorldChildGroup(cg, extCells, landCells, hasBounds, minX, maxX, minY, maxY);

      ovCount := OverrideCount(masterRec);
      for oIdx := 0 to ovCount - 1 do begin
        ovRec := OverrideByIndex(masterRec, oIdx);
        cg := ChildGroup(ovRec);
        if Assigned(cg) then
          ScanWorldChildGroup(cg, extCells, landCells, hasBounds, minX, maxX, minY, maxY);
      end;

      if landCells > 0 then begin
        Inc(foundCount);
        winFile := GetFileName(GetFile(WinningOverride(masterRec)));
        slComma.Add(edid);
        slOutTxt.Add(Format('%s  ; formID=%s win=%s landCells=%d extCells=%d bounds=[%d..%d, %d..%d]',
          [edid, fidStr, winFile, landCells, extCells, minX, maxX, minY, maxY]));

        if not firstJson then
          slOutJson.Add('  ,');
        firstJson := False;
        slOutJson.Add(Format(
          '  {"editorId": "%s", "formId": "%s", "winningPlugin": "%s", "landCells": %d, "extCells": %d, "minX": %d, "maxX": %d, "minY": %d, "maxY": %d}',
          [JsonEscape(edid), fidStr, JsonEscape(winFile), landCells, extCells, minX, maxX, minY, maxY]
        ));

        AddMessage(Format('[WRLD] %s (%s): %d LAND cells (ext=%d) bounds=[%d..%d, %d..%d]',
          [edid, fidStr, landCells, extCells, minX, maxX, minY, maxY]));
      end;
    end;
  end;

  slOutJson.Add(']');
  slOutTxt.Insert(1, '; OnlyPregenerateWorldSpaces=' + slComma.CommaText);

  slOutTxt.SaveToFile(outDir + 'GrassWorldspaces.txt');
  slOutJson.SaveToFile(outDir + 'GrassWorldspaces-Manifest.json');

  AddMessage(Format('WorldspacesWithGrass_FO4 done: %d LAND-bearing worldspaces written to %s', [foundCount, outDir]));

  slSeenWRLD.Free;
  slOutTxt.Free;
  slOutJson.Free;
  slComma.Free;
end;

end.
