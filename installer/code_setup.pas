{ code_setup.pas - part of winperf-mcp.iss: Setup's screens and the install.
  The screens' text is the text reviewed in build\p13-screens.md. }

type
  TClient = record
    Id, Shown: String;   // 'claude-desktop', 'Claude desktop'
    Kind: Integer;       // CK_* below
    FileLine: String;    // the file as the program prints it (masked), or why it cannot be edited
    Box: TNewCheckBox;
    Note: TNewStaticText;
    Defaulted: Boolean;  // its box was ticked once by the installer (an entry that must follow the program)
    ListMove: Boolean;   // the program itself reported the entry as pointing at another copy
    Asked: Boolean;      // ticked when the install started
    Outcome: String;     // the program's own line after registering
  end;

const
  CK_NOT_FOUND = 0;  // no settings file: the app is not installed, or was never opened
  CK_CAN = 1;        // can be registered
  CK_RUNNING = 2;    // the app is running: not until it is closed
  CK_MANY = 3;       // more than one settings file
  CK_FOREIGN = 4;    // an entry named winperf that this program did not write
  CK_DONE = 5;       // already registered by this program
  CK_MOVE = 6;       // registered by this program for the other copy: ticking moves it
  CK_OTHER = 7;      // the file cannot be edited; FileLine says why

var
  Clients: array[0..1] of TClient;
  ModeService, PevOn, PevShown, ServiceWasInstalled: Boolean;
  CurrentPlace: Integer;  // where the program is installed now: 0 nowhere, 1 the account's folder, 2 Program Files (with the service)
  ChoicesRead: Boolean;   // a silent install has read its switches
  ServiceRemoved: Boolean;    // this run removed the service (the choice went back to "AI assistant only")
  RemovalLeftFile: Boolean;   // ... and the removal could not ask Windows to delete its own file
  InstallDone, Reported: Boolean; // the file was unpacked; a "not finished" text was already shown
  PageWelcome, PageChoice, PageService, PageApps, PageChanges, PageResult: TWizardPage;
  AppsIntro: TNewStaticText;    // screen 4's first sentence
  AppsMemo: TNewMemo;           // screen 4's notes at the bottom
  AppsButton: TNewButton;       // [Check again]
  BtnCopy, BtnKeep, BtnRemove: TNewButton; // the result screen's buttons
  CopyNote: TNewStaticText;     // the sentence beside [Copy this text]
  PendingChoice: Boolean;       // a first install's prompt was answered No: the person chooses what to keep
  KeptByChoice: Boolean;        // ... and chose to keep the install without the service
  SilentKept: Boolean;          // ... in a silent install, which cannot ask: kept
  InstText, InstInstalled: String; // what the install has said so far, and where the program is
  RadioFront, RadioService: TNewRadioButton;
  ChoiceInBox: Boolean;  // screen 2: both choices' texts are in one box that scrolls (the page is too low for them)
  ChoiceNeeds: Integer;  // screen 2: the height the two choices need with each text under its choice
  ChoiceMemo: TNewMemo;  // screen 2: that box, when ChoiceInBox
  BoxPev: TNewCheckBox;
  MemoChanges, MemoResult: TNewMemo;
  ElevatedState: Integer; // 0 not needed, 1 ran and succeeded, 2 ran and failed, 3 never ran (the prompt answered No)
  ElevatedCode: Integer;
  ResultText: String;

procedure KeepChosen; forward;
procedure RemoveChosen; forward;

procedure InitClients;
begin
  Clients[0].Id := 'claude-desktop';
  Clients[0].Shown := 'Claude desktop';
  Clients[1].Id := 'antigravity';
  Clients[1].Shown := 'Antigravity';
end;

{ Where the program will be after this install. }
function FuturePlace: Integer;
begin
  if ModeService then Result := 2 else Result := 1;
end;

{ ---- the AI apps, as the program itself reports them (--list-clients; it only reads) ---------- }

{ Test builds only: a planted settings file stands for each app's own (/CLIENTFILE=). A debug
  build of the program accepts it; a release build refuses the option, and a released setup
  never passes it. }
function ClientFileArg: String;
begin
  Result := '';
#ifdef TestBuild
  if ExpandConstant('{param:CLIENTFILE|}') <> '' then Result := ' --client-file "' + ExpandConstant('{param:CLIENTFILE|}') + '"';
#endif
end;

procedure ReadClients(const Exe: String);
var
  Lines: TArrayOfString;
  Code, I, C: Integer;
  L, What: String;
begin
  for C := 0 to 1 do begin
    Clients[C].Kind := CK_NOT_FOUND;
    Clients[C].FileLine := '';
    Clients[C].ListMove := False;
  end;
  if not RunCapture(Exe, '--list-clients' + ClientFileArg, Lines, Code) then exit;
  C := -1;
  for I := 0 to GetArrayLength(Lines) - 1 do begin
    L := Lines[I];
    if StartsWith(L, Clients[0].Id + ' ') then C := 0
    else if StartsWith(L, Clients[1].Id + ' ') then C := 1
    else begin
      { a line that continues the app above: its file, or the note that it is running }
      if (C >= 0) and StartsWith(L, ' ') then begin
        if Has(L, 'is running') then begin
          if (Clients[C].Kind = CK_CAN) or (Clients[C].Kind = CK_MOVE) then Clients[C].Kind := CK_RUNNING;
        end else if Clients[C].FileLine = '' then
          Clients[C].FileLine := Trim(L);
      end;
      continue;
    end;
    What := Trim(Copy(L, Length(Clients[C].Id) + 1, Length(L)));
    if Has(What, 'no configuration file found') then Clients[C].Kind := CK_NOT_FOUND
    else if Has(What, 'configuration files found') then Clients[C].Kind := CK_MANY
    else if What = 'not registered' then Clients[C].Kind := CK_CAN
    else if Has(What, 'for another copy of it') then begin
      Clients[C].Kind := CK_MOVE;
      Clients[C].ListMove := True;
    end
    else if StartsWith(What, 'registered by this program') then Clients[C].Kind := CK_DONE
    else if Has(What, 'not written by it') or Has(What, 'does not start this program') then Clients[C].Kind := CK_FOREIGN
    else begin
      Clients[C].Kind := CK_OTHER;
      Clients[C].FileLine := What;
    end;
  end;
end;

{ Screen 4 lays itself out from the real height of each text: the note under an app is one line
  or three, depending on what was found and on the display's text size. (With fixed heights the
  app names were cut off on the second laptop.) }
procedure LayoutApps;
var
  C, Y: Integer;
begin
  AppsIntro.AdjustHeight;
  Y := AppsIntro.Top + AppsIntro.Height + ScaleY(8);
  AppsButton.Top := Y - ScaleY(3);
  for C := 0 to 1 do begin
    Clients[C].Box.Top := Y;
    if C = 0 then Y := AppsButton.Top + AppsButton.Height + ScaleY(2)
    else Y := Y + Clients[C].Box.Height + ScaleY(1);
    Clients[C].Note.Top := Y;
    Clients[C].Note.AdjustHeight;
    Y := Y + Clients[C].Note.Height + ScaleY(8);
  end;
  AppsMemo.Top := Y;
  if PageApps.SurfaceHeight - Y >= ScaleY(48) then AppsMemo.Height := PageApps.SurfaceHeight - Y
  else AppsMemo.Height := ScaleY(48);
end;

procedure ShowClients;
var
  C: Integer;
  T: String;
begin
  for C := 0 to 1 do begin
    { An app that can be set up right now is shown ticked, and the person can untick it
      (DESIGN D25, changed after the second-laptop test: left unticked, an app was silently not
      set up). So is an entry this program wrote earlier that must follow the program to a new
      place. The box is ticked once; a later [Check again] keeps what the person chose. }
    if (Clients[C].Kind = CK_DONE) and (CurrentPlace <> FuturePlace) then Clients[C].Kind := CK_MOVE;
    if ((Clients[C].Kind = CK_MOVE) or (Clients[C].Kind = CK_CAN)) and not Clients[C].Defaulted then begin
      Clients[C].Defaulted := True;
      Clients[C].Box.Checked := True;
    end;
    Clients[C].Box.Enabled := (Clients[C].Kind = CK_CAN) or (Clients[C].Kind = CK_MOVE);
    if not Clients[C].Box.Enabled then Clients[C].Box.Checked := False;
    case Clients[C].Kind of
      CK_NOT_FOUND: T := 'Not found on this PC.';
      CK_CAN: T := 'File: ' + Unmasked(Clients[C].FileLine);
      CK_RUNNING: T := Clients[C].Shown + ' is running. It rewrites its own settings file, so close it completely (also from the icons near the clock), then press Check again.';
      CK_MANY: T := 'More than one settings file was found, and the installer cannot tell which one the app reads. Not changed. docs\CLIENTS.md has the steps to do it by hand.';
      CK_FOREIGN: T := 'There is already an entry named winperf that this installer did not write. It is left exactly as it is.';
      CK_DONE: T := 'Already set up. Nothing to do.';
      CK_MOVE: T := 'This app''s entry points at the copy that this install replaces. Ticked: the entry is moved to the new copy, and any options you added stay. Unticked: the entry is left as it is and will stop working.';
    else
      T := 'Not changed: ' + Clients[C].FileLine + '.';
    end;
    Clients[C].Note.Caption := T;
  end;
  LayoutApps;
end;

procedure CheckAgainClick(Sender: TObject);
begin
  ReadClients(ExpandConstant('{tmp}\winperf-mcp.exe'));
  ShowClients;
end;

{ ---- screen 5: the complete list, with each undo ---------------------------------------------- }

function PevWord: String;
begin
  if PevOn then Result := 'on' else Result := 'off';
end;

function ChangesText: String;
var
  S, AppDir: String;
  N, C: Integer;
begin
  AppDir := ExpandConstant('{localappdata}\Programs\winperf-mcp');
  S := 'NOTHING HAS BEEN CHANGED YET. THIS IS THE COMPLETE LIST.' + NL + NL;
  if CurrentPlace <> 0 then
    S := S + 'Close your AI apps before you press Install: an app that is using winperf-mcp keeps its file open, and the file cannot then be replaced.' + NL + NL;
  S := S + 'AS YOU (' + Who + ') - no administrator rights:' + NL + NL +
#ifdef Signed
       '1. Create the folder ' + AppDir + ' and put winperf-mcp.exe and the uninstaller (unins000.exe, unins000.dat, unins000.msg) in it.' + NL +
#else
       '1. Create the folder ' + AppDir + ' and put winperf-mcp.exe and the uninstaller (unins000.exe, unins000.dat) in it.' + NL +
#endif
       '   Undo: Uninstall removes the folder.' + NL +
       '2. Add winperf-mcp to this account''s "Installed apps" list in Windows Settings.' + NL +
       '   Undo: Uninstall removes the entry.' + NL;
  N := 2;
  for C := 0 to 1 do
    if Clients[C].Box.Checked then begin
      N := N + 1;
      S := S + IntToStr(N) + '. ' + Clients[C].Shown + ': copy its settings file to a backup beside it (the same name with .winperf-backup- and the time), then ';
      if Clients[C].Kind = CK_MOVE then S := S + 'change the entry named winperf so that it starts the new copy. Options you added to it stay.' + NL
      else S := S + 'add one entry named winperf.' + NL;
      S := S + '   Undo: Uninstall removes the entry and the backup, while the entry still starts this program.' + NL;
    end else if Clients[C].Kind = CK_MOVE then
      S := S + '   ' + Clients[C].Shown + ': NOT changed, because you unticked it. Its entry is left as it is and will stop working.' + NL;
  if N > 2 then begin
    N := N + 1;
    S := S + IntToStr(N) + '. Note in ' + DataDir + '\registrations.json which entries were added, so that they can be removed exactly.' + NL +
         '   Undo: Uninstall removes it.' + NL;
  end;
  S := S + NL + 'Later, when an AI app uses the program, the program creates its log, ' + DataDir + '\logs\frontend.log.' + NL +
       '   Undo: Uninstall removes it.' + NL + NL;
  if not ModeService and (CurrentPlace = 2) then begin
    { back from the service to the AI assistant only: the installed copy removes the service,
      before anything is unpacked }
    S := S + 'AS ADMINISTRATOR - Windows will ask once, for these lines only, and before anything above is done:' + NL + NL +
         'Stop and remove the Windows service winperf-mcp, its settings, its event session and permission if there were any, and its log folder C:\ProgramData\winperf-mcp. The program in ' + ProgramFilesDir + ' does this itself; a running program cannot delete its own file, so it renames itself, and Windows deletes the renamed file and the folder the next time Windows restarts.' + NL +
         '   Undo: run this installer again and choose "With the background service".' + NL + NL +
         'WHEN WINDOWS ASKS: the prompt should name winperf-mcp.exe in ' + ProgramFilesDir + '. If it names anything else, choose No. If the answer is No, nothing is changed.' + NL;
  end else if not ModeService then begin
    S := S + 'AS ADMINISTRATOR: nothing. Windows will not ask.' + NL;
  end else begin
    S := S + 'AS ADMINISTRATOR - Windows will ask once, for these lines only:' + NL + NL +
         IntToStr(N + 1) + '. Create ' + ProgramFilesDir + ' and copy winperf-mcp.exe into it, compared byte for byte with the file you unpacked. Only administrators can change that folder.' + NL +
         IntToStr(N + 2) + '. Register the Windows service winperf-mcp: runs that file, starts with Windows, has every Windows privilege removed except one harmless one, cannot write outside its own folders, and has no firewall opening.' + NL +
         IntToStr(N + 3) + '. Allow exactly one account to use it: ' + Who + ' (and Windows itself).' + NL +
         IntToStr(N + 4) + '. Create C:\ProgramData\winperf-mcp\logs for the service''s log.' + NL +
         IntToStr(N + 5) + '. Start the service.' + NL;
    if PevOn then
      S := S + IntToStr(N + 6) + '. Record when programs start and stop: YES. Adds one real-time event session (winperf-mcp-procevents) and one permission for the service to run it.' + NL
    else
      S := S + IntToStr(N + 6) + '. Record when programs start and stop: NO. (Nothing is added for this.)' + NL;
    S := S + NL + 'Undo for ' + IntToStr(N + 1) + ' to ' + IntToStr(N + 6) + ': Uninstall removes all of it. Windows asks for an administrator once.' + NL + NL +
         'After line ' + IntToStr(N + 1) + ' is checked, the unpacked copy from line 1 is deleted: with the service there is one copy of the program, the one in Program Files. The uninstaller stays in line 1''s folder.' + NL + NL +
         'WHEN WINDOWS ASKS: the prompt should name winperf-mcp.exe and, under "Show more details", this location:' + NL +
         '   ' + UserExe + NL +
#ifdef Signed
         'The prompt should say "Verified publisher" and show the same name as this installer''s own signature (in File Explorer: right-click the installer, Properties, Digital Signatures). If it says the publisher is unknown, or names any other program or location, choose No.' + NL;
#else
         'The publisher will be shown as unknown, because this release is not signed. If the prompt names any other program or location, choose No.' + NL;
#endif
  end;
  Result := S;
end;

{ ---- the wizard's pages ----------------------------------------------------------------------- }

function AddMemo(const Page: TWizardPage; const Top, Height: Integer; const Text: String): TNewMemo;
begin
  Result := TNewMemo.Create(Page);
  Result.Parent := Page.Surface;
  Result.Left := 0;
  Result.Top := Top;
  Result.Width := Page.SurfaceWidth;
  Result.Height := Height;
  Result.ScrollBars := ssVertical;
  Result.ReadOnly := True;
  Result.WordWrap := True;
  Result.Text := Text;
end;

{ A text that wraps, as high as its words need at this display's text size. }
function AddNote(const Page: TWizardPage; const Left, Top: Integer; const Text: String): TNewStaticText;
begin
  Result := TNewStaticText.Create(Page);
  Result.Parent := Page.Surface;
  Result.AutoSize := False;
  Result.WordWrap := True;
  Result.Left := Left;
  Result.Top := Top;
  Result.Width := Page.SurfaceWidth - Left;
  Result.Caption := Text;
  Result.AdjustHeight;
end;

procedure CopyResultClick(Sender: TObject);
begin
  CopyMasked(MemoResult);
end;

procedure KeepClick(Sender: TObject);
begin
  KeepChosen;
end;

procedure RemoveClick(Sender: TObject);
begin
  RemoveChosen;
end;

{ The result screen's buttons. While a choice is open (a first install's prompt was answered
  No) the two choices are shown, neither is the default, and Finish is not available. }
procedure ShowResultButtons;
var
  Row: Integer;
begin
  BtnKeep.Visible := PendingChoice;
  BtnRemove.Visible := PendingChoice;
  BtnCopy.Visible := not PendingChoice;
  CopyNote.Visible := not PendingChoice;
  if PendingChoice then begin
    MemoResult.Height := PageResult.SurfaceHeight - ScaleY(60);
    BtnKeep.Top := PageResult.SurfaceHeight - ScaleY(54);
    BtnRemove.Top := PageResult.SurfaceHeight - ScaleY(26);
  end else begin
    { the button and its sentence share the bottom row; the row is as high as the taller one }
    CopyNote.AdjustHeight;
    Row := BtnCopy.Height;
    if CopyNote.Height > Row then Row := CopyNote.Height;
    MemoResult.Height := PageResult.SurfaceHeight - Row - ScaleY(7);
    BtnCopy.Top := PageResult.SurfaceHeight - Row;
    CopyNote.Top := BtnCopy.Top + (Row - CopyNote.Height) div 2;
  end;
  MemoResult.Text := ResultText;
  WizardForm.NextButton.Enabled := not PendingChoice;
end;

procedure InitializeWizard;
var
  C, Y: Integer;
  B: TNewButton;
  N, N2: TNewStaticText;
  T1, T2: String;
begin
  InitClients;
  ServiceWasInstalled := ServiceInstalled;
  if ServiceWasInstalled and FileExists(ServiceExe) then CurrentPlace := 2
  else if FileExists(UserExe) then CurrentPlace := 1
  else CurrentPlace := 0;

  { screen 1: welcome }
  PageWelcome := CreateCustomPage(wpWelcome, 'winperf-mcp {#AppVer}', 'What this is, and what the installer does');
  AddMemo(PageWelcome, 0, PageWelcome.SurfaceHeight,
    'A program your AI assistant can start to measure this PC: what is using the processor, memory, disk, graphics card and network, what starts with Windows, and what Windows recorded when something went wrong. It only reads. It changes no setting and stops no program.' + NL + NL +
    'This installer downloads nothing and contacts no server, now or later. There is no update check and nothing is reported to anyone. The program is the same: it contacts nothing unless you switch on its one optional network test.' + NL + NL +
    'Before anything is changed you will see the complete list of changes, each with its undo.' + NL + NL +
#ifdef Signed
    'Publisher: RacerX64 (github.com/RacerX64/winperf-mcp). This release is signed. The author signs as an individual, so Windows shows the author''s own name as the verified publisher, not "RacerX64".');
#else
    'Publisher: RacerX64 (github.com/RacerX64/winperf-mcp). This release is not signed: Windows may warn that the publisher is unknown.');
#endif

  { screen 2: the choice }
  PageChoice := CreateCustomPage(PageWelcome.ID, 'Which install?', 'You can change this later by running the installer again.');
  RadioFront := TNewRadioButton.Create(PageChoice);
  RadioFront.Parent := PageChoice.Surface;
  RadioFront.Top := 0;
  RadioFront.Height := ScaleY(17);
  RadioFront.Width := PageChoice.SurfaceWidth;
  RadioFront.Caption := 'For my AI assistant only - no administrator rights needed';
  RadioFront.Font.Style := [fsBold];
  T1 := 'The assistant starts the program when it has a question and the program ends with it. It sees what your own account can see. It cannot look back in time. Of programs that belong to Windows itself it sees that they run and how busy they are, not their file, version or other details.' + NL +
    'Adds to this PC, all in your own account: a folder with the program and its uninstaller, an entry in Windows'' Installed apps, one entry in each AI app you tick, and later a small log of which questions were asked. The complete list, with each undo, comes before anything is changed.';
  N := AddNote(PageChoice, ScaleX(18), RadioFront.Top + RadioFront.Height + ScaleY(2), T1);
  RadioService := TNewRadioButton.Create(PageChoice);
  RadioService.Parent := PageChoice.Surface;
  RadioService.Top := N.Top + N.Height + ScaleY(10);
  RadioService.Height := ScaleY(17);
  RadioService.Width := PageChoice.SurfaceWidth;
  RadioService.Caption := 'With the background service - Windows asks for an administrator once';
  RadioService.Font.Style := [fsBold];
  T2 := 'Everything above, and a small service that runs all the time. It keeps the last hour of measurements in memory, so the assistant can answer "what happened ten minutes ago?", and it can read more about programs that belong to Windows itself: more of them, not all. Windows protects some of its own even from the service. Of another person''s programs, when two people are signed in, it opens none. Its look back in time covers them like every program: their names and how busy they were, and, if you tick the recording option, when each started and stopped.' + NL +
    'Adds to this PC: the same, except that the program itself goes to Program Files; and one Windows service that starts with Windows, and a log folder. The service sends nothing over the network, no firewall opening is added, and it takes orders only from your account.';
  N2 := AddNote(PageChoice, ScaleX(18), RadioService.Top + RadioService.Height + ScaleY(2), T2);
  { Each choice has its text under it, when the page is high enough for both. With large text
    on a small screen it is not: Windows does not let the window grow past the screen, so the
    page stays low while the words get bigger (seen in CI at 18 point: 743 needed, 506 there).
    Then the two choices stand together at the top and both texts go, each under its choice's
    name, into one box that scrolls, as screen 3's text does. No sentence is shortened. }
  ChoiceNeeds := N2.Top + N2.Height;
  ChoiceInBox := ChoiceNeeds > PageChoice.SurfaceHeight;
  if ChoiceInBox then begin
    N.Visible := False;
    N2.Visible := False;
    RadioService.Top := RadioFront.Top + RadioFront.Height + ScaleY(4);
    Y := RadioService.Top + RadioService.Height + ScaleY(8);
    ChoiceMemo := AddMemo(PageChoice, Y, PageChoice.SurfaceHeight - Y,
      'FOR MY AI ASSISTANT ONLY' + NL + T1 + NL + NL + 'WITH THE BACKGROUND SERVICE' + NL + T2);
  end;
  RadioService.Checked := (Switch('MODE', '') = 'service') or ((Switch('MODE', '') = '') and ServiceWasInstalled);
  RadioFront.Checked := not RadioService.Checked;

  { screen 3: the service }
  PageService := CreateCustomPage(PageChoice.ID, 'The background service', 'Who may use it, and one option');
  N := AddNote(PageService, 0, 0,
    'Who may use it: the person signed in now, and Windows itself. Nobody else on this PC, and nothing from the network.' + NL +
    'Signed in now: ' + Who + NL +
    'If an administrator types their password for you in a moment, the service is still set up for the person shown above, not for the administrator.');
  BoxPev := TNewCheckBox.Create(PageService);
  BoxPev.Parent := PageService.Surface;
  BoxPev.Top := N.Top + N.Height + ScaleY(8);
  BoxPev.Height := ScaleY(17);
  Y := BoxPev.Top + BoxPev.Height + ScaleY(6);
  BoxPev.Width := PageService.SurfaceWidth;
  BoxPev.Caption := 'Record when programs start and stop (optional)';
  BoxPev.Font.Style := [fsBold];
  AddMemo(PageService, Y, PageService.SurfaceHeight - Y,
    'WITH THE BOX TICKED, the service keeps the file name of every program that starts or stops (for example setup.exe; never its folder, its command line or a document''s name). That means every program on this PC, including those of another person who is signed in at the same time. The names are kept in memory only: about two hours'' worth on a quiet PC, a few minutes'' worth when the PC is very busy, and gone when the service stops or the PC restarts. Now and then one of those file names is also written in the service''s log file. Windows gets one real-time event session and one permission for the service to run it.' + NL + NL +
    'WITH THE BOX EMPTY, none of that is kept or added. The cost: when the assistant looks back in time, it sees programs only at the moments the service takes a sample, every 10 to 30 seconds. A program that started and finished between two samples - an updater, a script, an installer''s helper - will be missing from the answer.' + NL + NL +
    'You can switch this later without reinstalling: winperf-mcp.exe --process-events on (or off), from an administrator terminal.');

  { screen 4: the AI apps }
  PageApps := CreateCustomPage(PageService.ID, 'Tell your AI apps about winperf-mcp', 'One entry in each app''s own settings file, only where you tick');
  AppsIntro := AddNote(PageApps, 0, 0,
    'Each app ticked below gets one entry added to its own settings file: an entry named winperf, and nothing else. A backup of the file is made beside it first. An app is ticked when it can be set up right now; untick it to leave that app alone. An entry the installer did not write is never changed or removed.');
  for C := 0 to 1 do begin
    Clients[C].Box := TNewCheckBox.Create(PageApps);
    Clients[C].Box.Parent := PageApps.Surface;
    Clients[C].Box.Width := PageApps.SurfaceWidth - ScaleX(108);
    Clients[C].Box.Height := ScaleY(17);
    Clients[C].Box.Caption := Clients[C].Shown;
    Clients[C].Box.Font.Style := [fsBold];
    Clients[C].Note := AddNote(PageApps, ScaleX(18), 0, '');
  end;
  AppsButton := TNewButton.Create(PageApps);
  AppsButton.Parent := PageApps.Surface;
  AppsButton.Caption := 'Check again';
  AppsButton.Left := PageApps.SurfaceWidth - ScaleX(100);
  AppsButton.Width := ScaleX(100);
  AppsButton.Height := ScaleY(23);
  AppsButton.OnClick := @CheckAgainClick;
  AppsMemo := AddMemo(PageApps, 0, ScaleY(48),
    'ChatGPT desktop: not set up by this installer. It has not been confirmed to work with this program. To try it yourself, add a server in the app''s own settings with the name winperf, the command shown on the last screen, and the argument --stdio.' + NL + NL +
    'A LOG YOU SHOULD KNOW ABOUT. Each time an AI app starts this program, the program writes a few lines to a log in your own folder:' + NL +
    '   ' + DataDir + '\logs\frontend.log' + NL +
    'It records when the program started, its settings, and the name and options of each question the assistant asked (for example process_detail pid=1234) - never an answer. Only your account can read it. It never grows beyond half a megabyte; the oldest lines are dropped. It exists so that a problem report can show what happened.' + NL +
    'To turn it off: after installing, add --no-log-file after --stdio in the app''s entry. The entry stays this program''s own: uninstall still removes it, with what you added.');

  LayoutApps;

  { screen 5: what will change }
  PageChanges := CreateCustomPage(PageApps.ID, 'What will change', 'Nothing has been changed yet. Every line has its undo.');
  MemoChanges := AddMemo(PageChanges, 0, PageChanges.SurfaceHeight, '');

  { screen 6: the result, after the install }
  PageResult := CreateCustomPage(wpInstalling, 'Result', 'What was done, and the check');
  MemoResult := AddMemo(PageResult, 0, PageResult.SurfaceHeight - ScaleY(30), '');
  B := TNewButton.Create(PageResult);
  B.Parent := PageResult.Surface;
  B.Caption := 'Copy this text';
  B.Left := 0;
  B.Top := PageResult.SurfaceHeight - ScaleY(25);
  B.Width := ScaleX(110);
  B.Height := ScaleY(23);
  B.OnClick := @CopyResultClick;
  BtnCopy := B;
  CopyNote := AddNote(PageResult, ScaleX(120), B.Top, CopyNoteText);
  BtnKeep := TNewButton.Create(PageResult);
  BtnKeep.Parent := PageResult.Surface;
  BtnKeep.Caption := 'Keep the install for my AI assistant only';
  BtnKeep.Left := 0;
  BtnKeep.Width := ScaleX(260);
  BtnKeep.Height := ScaleY(23);
  BtnKeep.Visible := False;
  BtnKeep.OnClick := @KeepClick;
  BtnRemove := TNewButton.Create(PageResult);
  BtnRemove.Parent := PageResult.Surface;
  BtnRemove.Caption := 'Remove what was just installed';
  BtnRemove.Left := 0;
  BtnRemove.Width := ScaleX(260);
  BtnRemove.Height := ScaleY(23);
  BtnRemove.Visible := False;
  BtnRemove.OnClick := @RemoveClick;
  { lay the bottom row out now: the button and its sentence get their places from each other's
    heights, which CI's layout check reads before any result is shown (run 48850793540) }
  ShowResultButtons;
end;

{ ---- starting, and moving between pages ------------------------------------------------------- }

{ Screen 0. Shown before the wizard exists, so it is a message window. }
function InitializeSetup(): Boolean;
var
  T: String;
begin
  Result := True;
  if IsAdmin then begin
    Log('started with administrator rights');
#ifdef TestBuild
    { CI's runner is always elevated, so a test build goes on when told to. A released setup
      has no such switch. }
    if Switch('ALLOWELEVATEDFORTEST', '') = 'yes' then exit;
#endif
    T :=
      'winperf-mcp Setup cannot continue as administrator' + NL + NL +
      'This installer was started with administrator rights ("Run as administrator", or from an administrator''s window). It does not need them and will not use them.' + NL + NL +
      'Why it stops: most of what it does belongs to your own account - the program your AI app starts, and the entry in that app''s settings. Started as administrator it could set those up for the wrong person, and it would unpack and run a downloaded file with full rights before you had seen what it will do.' + NL + NL +
      'Close this window and start the installer normally, by double-clicking it. If you choose the background service, Windows will ask for an administrator once, for that one step only, after you have seen the complete list of changes.' + NL + NL +
      'Nothing was changed on this PC.';
    { A silent run shows no window, whatever other switches it was given: a script that passed
      /VERYSILENT without /SUPPRESSMSGBOXES would wait on a box nobody sees. The text goes to
      the /RESULT file (when one was named) and the log; nothing else is written in this run.
      Setup then ends with exit code 1, Inno Setup's code for "did not start". }
    SaveResult(T);
    if not WizardSilent then SuppressibleMsgBox(T, mbError, MB_OK, IDOK);
    Result := False;
  end;
end;

function ShouldSkipPage(PageID: Integer): Boolean;
begin
  Result := (PageID = PageService.ID) and not RadioService.Checked;
end;

{ The choices as they stand. A silent install shows no screens, so there they come from the
  switches: /MODE= (read when the pages were made), /PROCESSEVENTS=, /CLIENTS=. }
procedure ReadChoices;
var
  V: Cardinal;
  C: Integer;
  Want: String;
begin
  ModeService := RadioService.Checked;
  PevOn := BoxPev.Checked;
  if WizardSilent then begin
    Want := Switch('PROCESSEVENTS', '');
    if Want <> '' then PevOn := Want = 'on'
    else if RegQueryDWordValue(HKEY_LOCAL_MACHINE, SERVICE_KEY + '\Parameters', 'ProcessEvents', V) then PevOn := V = 1;
    Want := ',' + Switch('CLIENTS', 'none') + ',';
    for C := 0 to 1 do
      Clients[C].Box.Checked := Clients[C].Box.Enabled and Has(Want, ',' + Clients[C].Id + ',');
  end;
end;

procedure CurPageChanged(CurPageID: Integer);
var
  V: Cardinal;
begin
  if CurPageID = PageService.ID then begin
    { an upgrade shows the setting the service has now }
    if not PevShown and ServiceWasInstalled and
       RegQueryDWordValue(HKEY_LOCAL_MACHINE, SERVICE_KEY + '\Parameters', 'ProcessEvents', V) then begin
      BoxPev.Checked := V = 1;
      BoxPev.Caption := 'Record when programs start and stop (optional) - this is the current setting';
    end;
    PevShown := True;
  end;
  if CurPageID = PageChanges.ID then begin
    ReadChoices;
    MemoChanges.Text := ChangesText;
    WizardForm.NextButton.Caption := 'Install';
  end;
  if CurPageID = PageResult.ID then begin
    WizardForm.NextButton.Caption := 'Finish';
    WizardForm.BackButton.Visible := False;
    WizardForm.CancelButton.Visible := False;
#ifdef TestBuild
    { A test makes the choice here, where a person would press one of the two buttons. Not at
      the end of Setup: while the choice is open Finish is unavailable, so a silent run never
      got that far and waited with the page showing (CI run 48790860136). }
    if PendingChoice and (Switch('TESTCHOICE', '') <> '') then begin
      if Switch('TESTCHOICE', '') = 'remove' then RemoveChosen else KeepChosen;
    end;
#endif
    ShowResultButtons;
  end;
end;

function NextButtonClick(CurPageID: Integer): Boolean;
var
  C: Integer;
  HasApp: Boolean;
begin
  Result := True;
  if CurPageID = PageChoice.ID then begin
    { the apps are looked at once the choice is known; the program only reads here }
    ModeService := RadioService.Checked;
    ExtractTemporaryFile('winperf-mcp.exe');
    ReadClients(ExpandConstant('{tmp}\winperf-mcp.exe'));
    ShowClients;
  end;
  if (CurPageID = PageApps.ID) and not WizardSilent then begin
    { nothing ticked, and no app set up already: said before going on, with No as the default }
    HasApp := False;
    for C := 0 to 1 do
      if Clients[C].Box.Checked or (Clients[C].Kind = CK_DONE) then HasApp := True;
    if not HasApp then
      Result := MsgBox('No AI app is ticked. The program will be installed, but no AI app will know about it, so your assistant cannot use it yet. Go on without setting up an app?',
                       mbConfirmation, MB_YESNO or MB_DEFBUTTON2) = IDYES;
  end;
end;

{ ---- the install ------------------------------------------------------------------------------ }

{ The one administrator step. Windows gives the shell only how it ended:
    1  the program ran and exited 0
    2  the program ran and exited with an error (its own window stays, --wait-on-error)
    3  the program never ran: the prompt was answered No, or closed (Windows error 1223) }
function ElevatedInstall: Integer;
var
  Params: String;
  Code: Integer;
begin
  Params := '--install-service --process-events ' + PevWord + ' --start';
  if not WizardSilent then Params := Params + ' --wait-on-error';
  Code := 0;
#ifdef TestBuild
  { CI cannot answer a prompt with No, nor make the step fail: a test build is told to act as if }
  if Switch('TESTFAIL', '') = 'elevated-no' then begin
    ElevatedCode := 1223;
    Result := 3;
    exit;
  end;
  if Switch('TESTFAIL', '') = 'elevated-fail' then begin
    ElevatedCode := 1;
    Result := 2;
    exit;
  end;
#endif
  if not ShellExec('runas', UserExe, Params, '', SW_SHOWNORMAL, ewWaitUntilTerminated, Code) then Result := 3
  else if Code = 0 then Result := 1
  else Result := 2;
  ElevatedCode := Code;
  Log('the administrator step: state ' + IntToStr(Result) + ', code ' + IntToStr(Code));
end;

{ The second half of the install: the AI apps, the read-only check, and the result. Reached at
  once, or after the person chose to keep a first install whose prompt was answered No. }
procedure FinishInstall;
var
  Installed, S, ClientFile, Title: String;
  Lines: TArrayOfString;
  Code, C, I, FinalPlace: Integer;
  TokenFail, OtherFail, AppStarted, LeftEntry, AnyApp, NoApp: Boolean;
begin
  LeftEntry := False;
  Installed := InstInstalled;
  S := InstText;
  AppStarted := False;
  if ElevatedState <> 2 then begin
    ClientFile := ClientFileArg;
    for C := 0 to 1 do
      if Clients[C].Asked then begin
        Clients[C].Outcome := Clients[C].Shown + ': the program could not be started to register it.';
        if RunCapture(Installed, '--register-client ' + Clients[C].Id + ClientFile, Lines, Code) then begin
          Clients[C].Outcome := Clients[C].Shown + ': no answer (exit code ' + IntToStr(Code) + ').';
          { the program's own last line about this app; its "will ..." lines announce, they are not the outcome }
          for I := 0 to GetArrayLength(Lines) - 1 do
            if StartsWith(Lines[I], Clients[C].Shown) and not Has(Lines[I], ': will ') then Clients[C].Outcome := Lines[I];
          if Has(Clients[C].Outcome, 'was started while this ran') then AppStarted := True;
        end;
        S := S + '- ' + Clients[C].Outcome + NL;
      end;
  end;
  { where the program is now, and what that means for an entry that was not moved }
  if Installed = ServiceExe then FinalPlace := 2 else FinalPlace := 1;
  for C := 0 to 1 do begin
    if Clients[C].Kind = CK_DONE then
      S := S + '- ' + Clients[C].Shown + ': already set up. Nothing to do.' + NL;
    if (Clients[C].Kind = CK_MOVE) and (not Clients[C].Asked or (ElevatedState = 2)) and
       (Clients[C].ListMove or (FinalPlace <> CurrentPlace)) then begin
      LeftEntry := True;
      S := S + '- ' + Clients[C].Shown + ': the entry was left as it is. It points at a copy of the program that is no longer there, and will not work until it is moved. To move it later:' + NL +
           '     & "' + Installed + '" --register-client ' + Clients[C].Id + NL;
    end;
  end;
  if AppStarted then
    S := S + '  Close that app and run the installer again, or register it later:  winperf-mcp.exe --register-client <name>' + NL;

  { is any AI app set up now? If none is, that is said in a block of its own and in the title:
    on the second laptop this case read as finished, and the assistant answered without winperf. }
  AnyApp := False;
  for C := 0 to 1 do begin
    if Clients[C].Kind = CK_DONE then AnyApp := True;
    if Clients[C].Asked and (ElevatedState <> 2) and
       (Has(Clients[C].Outcome, ': registered.') or Has(Clients[C].Outcome, 'now starts the installed copy') or
        Has(Clients[C].Outcome, 'already registered by this program')) then AnyApp := True;
  end;
  NoApp := not AnyApp and not LeftEntry and (ElevatedState <> 2);
  if NoApp then
    S := S + NL + 'NO AI APP WAS SET UP' + NL +
         'The program is installed, but no AI app has been told about it, so your assistant cannot use it yet.' + NL +
         'To set one up: close the app completely, then run this installer again and leave the app ticked, or run:' + NL +
         '     & "' + Installed + '" --register-client claude-desktop' + NL +
         '     & "' + Installed + '" --register-client antigravity' + NL;

  { the read-only check, whatever it shows }
  TokenFail := False;
  OtherFail := False;
  S := S + NL + 'Checked just now (this check only reads):' + NL;
  if RunCapture(Installed, '--verify-install', Lines, Code) then begin
    S := S + Join(Lines, '   ');
    for I := 0 to GetArrayLength(Lines) - 1 do
      if StartsWith(Lines[I], 'FAIL') then begin
        { an entry the person chose to leave is reported above; the check failing on it is expected }
        if Has(Lines[I], 'not write-restricted yet') then TokenFail := True
        else if not (LeftEntry and Has(Lines[I], 'names another copy')) then OtherFail := True;
      end;
  end else begin
    S := S + '   the check could not be run' + NL;
    OtherFail := True;
  end;

  if SilentKept then Title := 'NOT FINISHED - KEPT FOR THE AI ASSISTANT ONLY (A SILENT INSTALL CANNOT ASK)'
  else if (ElevatedState >= 2) and not KeptByChoice then Title := 'NOT FINISHED'
  else if OtherFail then Title := 'INSTALLED, WITH A PROBLEM'
  else if TokenFail then Title := 'INSTALLED - RESTART WINDOWS ONCE'
  else if LeftEntry then Title := 'INSTALLED - ONE APP''S ENTRY WAS LEFT AS IT IS'
  else if NoApp then Title := 'INSTALLED - NO AI APP WAS SET UP'
  else Title := 'INSTALLED';
  if TokenFail and not OtherFail then
    S := S + NL + 'One of the service''s restrictions is not in force yet on this PC. Restart Windows once, then run the check again (the command is below). The service works in the meantime.' + NL;
  if LeftEntry then
    S := S + NL + 'The check above fails for the app whose entry was left: that is expected until the entry is moved.' + NL;
  if OtherFail then
    S := S + NL + 'Please make a diagnostics file (below) and open an issue.' + NL;

  { when the install changed place, or did not finish: the state of the PC, said plainly }
  if ServiceRemoved or (ElevatedState >= 2) or ((CurrentPlace <> 0) and (FinalPlace <> CurrentPlace)) then begin
    S := S + NL + 'THE STATE OF THIS PC NOW' + NL;
    if ServiceInstalled then S := S + '- The background service: installed.' + NL
    else if ServiceRemoved then S := S + '- The background service: removed.' + NL
    else S := S + '- The background service: not installed.' + NL;
    S := S + '- The program: ' + Installed + NL +
         '- AI apps: as listed under "What was done" above.' + NL;
    if (ElevatedState >= 2) and not KeptByChoice then S := S + '- What to do: run this installer again.' + NL;
  end;
  if ServiceRemoved and RemovalLeftFile then
    S := S + NL + 'ONE FILE COULD NOT BE REMOVED' + NL + 'Windows could not be asked to delete the old program in ' + ProgramFilesDir + '. Delete that folder yourself, as administrator.' + NL
  else if ServiceRemoved and (RenamedLeftover <> '') then
    S := S + NL + LeftoverText;

  S := S + NL + 'NEXT' + NL;
  for C := 0 to 1 do
    if Clients[C].Asked and Has(Clients[C].Outcome, 'Start the app again') then
      S := S + '- Close ' + Clients[C].Shown + ' completely and start it again. Then ask it: "Use winperf to show what is using my PC right now."' + NL;
  { the skill is added in Claude by the person, never by Setup: it is named when Claude desktop
    is set up at the end of this run (registered or moved now, or set up before) and the run
    finished. The address is text; Setup contacts nothing. }
  if not StartsWith(Title, 'NOT FINISHED') and
     ((Clients[0].Kind = CK_DONE) or
      (Clients[0].Asked and (ElevatedState <> 2) and
       (Has(Clients[0].Outcome, ': registered.') or Has(Clients[0].Outcome, 'now starts the installed copy') or
        Has(Clients[0].Outcome, 'already registered by this program')))) then
    S := S + '- Optional, for better answers in Claude: add the skill, if you have not yet. It is the file winperf-diagnostics-skill.zip on the release''s page (github.com/RacerX64/winperf-mcp/releases). This installer does not add it; the guide says how (docs/INSTALL.md, section 6).' + NL;
  S := S + NL + 'FOR LATER' + NL +
       '- The program: ' + Installed + NL +
       '- To remove it: Windows Settings, Apps, Installed apps, winperf-mcp, Uninstall.' + NL +
       '- To report a problem: this command writes one text file that you can read before you attach it to a GitHub issue. It is never sent anywhere by the program.' + NL +
       '     & "' + Installed + '" --diagnostics "$env:USERPROFILE\Desktop\winperf-diagnostics.txt"' + NL +
       '- To repeat the check above:' + NL +
       '     & "' + Installed + '" --verify-install' + NL;
  ResultText := Title + NL + NL + S;
  SaveResult(ResultText);
#ifdef TestBuild
  { CI's proof of the Copy button: the same call the button makes, on the same text box }
  if Switch('COPYTEST', '') = 'yes' then begin
    MemoResult.Text := ResultText;
    CopyMasked(MemoResult);
  end;
#endif
end;

{ What Setup does once the file is unpacked: the one administrator step, if the service was
  chosen, and then the rest - unless a first install's prompt was answered No, which leaves the
  person a choice (the design reviewer, 2026-12-10). }
procedure DoInstall;
var
  Installed, S: String;
  Lines: TArrayOfString;
  Code: Integer;
  Asks: Boolean;
begin
  InstallDone := True;
  PendingChoice := False;
  KeptByChoice := False;
  SilentKept := False;
  Installed := UserExe;
  S := 'What was done:' + NL;
  if ServiceRemoved then
    S := S + '- Windows asked for an administrator: approved. The background service was removed.' + NL;
  S := S + '- Unpacked the program.' + NL;
  ElevatedState := 0;
  if ModeService then begin
    ElevatedState := ElevatedInstall;
    if ElevatedState = 1 then begin
      S := S + '- Windows asked for an administrator: approved. The service step finished without error.' + NL;
      Sleep(2000); { the service was started a moment ago: give it time to open its pipe before it is asked }
      { the copy in Program Files must be the installed one before the unpacked copy goes }
      if RunCapture(ServiceExe, '--verify-install', Lines, Code) and (GetArrayLength(Lines) >= 2) and
         StartsWith(Lines[0], 'ok') and StartsWith(Lines[1], 'ok') then begin
        Installed := ServiceExe;
        if DeleteFile(UserExe) then S := S + '- Deleted the unpacked copy: the program is now the one in Program Files.' + NL
        else S := S + '- The unpacked copy could not be deleted: ' + UserExe + NL;
      end else
        S := S + '- The copy in Program Files did not pass its check, so the unpacked copy was kept.' + NL;
    end else if (ElevatedState = 3) and (CurrentPlace = 0) then begin
      S := S + '- Windows asked for an administrator and the answer was No (Windows error ' + IntToStr(ElevatedCode) + '). The service was not installed and nothing in Program Files or in Windows'' services was changed.' + NL;
    end else if ElevatedState = 3 then
      S := S + '- Windows asked for an administrator and the answer was No (Windows error ' + IntToStr(ElevatedCode) + '). The service was not installed and nothing in Program Files or in Windows'' services was changed. The program was unpacked for your account only, so your AI assistant can use it without the service. Run the installer again to add the service, or uninstall to remove everything.' + NL
    else
      S := S + '- The service step reported an error (exit code ' + IntToStr(ElevatedCode) + '). Its own window shows why and waits for Enter. Whatever it had changed, it undid. Nothing more was done: no AI app was changed.' + NL;
  end;

  InstText := S;
  InstInstalled := Installed;
  if (ElevatedState = 3) and (CurrentPlace = 0) then begin
    { nothing was installed before this run. A person is asked; a silent install cannot be. }
    Asks := not WizardSilent;
#ifdef TestBuild
    if Switch('TESTCHOICE', '') <> '' then Asks := True;
#endif
    if Asks then begin
      PendingChoice := True;
      ResultText := 'NOT FINISHED - CHOOSE WHAT TO KEEP' + NL + NL +
        'Windows asked for an administrator and the answer was No. The background service was not installed, and nothing in Program Files or in Windows'' services was changed.' + NL + NL +
        'So far: the program was unpacked for your account only. No AI app has been changed.' + NL + NL +
        '[Keep the install for my AI assistant only]' + NL +
        '   The program stays, without the service, and the AI apps you ticked are set up. The service can be added later by running this installer again.' + NL +
        '[Remove what was just installed]' + NL +
        '   The program, its uninstaller and its Installed apps entry are removed. This PC is then as it was before you started.' + NL;
      Log('--- a choice is open ---' + NL + ResultText);
      exit;
    end;
    SilentKept := True;
  end;
  FinishInstall;
end;

{ [Keep the install for my AI assistant only] }
procedure KeepChosen;
begin
  PendingChoice := False;
  KeptByChoice := True;
  InstText := InstText + '- You chose to keep the install for your AI assistant only. The service can be added later by running this installer again.' + NL;
  FinishInstall;
  if not WizardSilent then ShowResultButtons;
end;

{ [Remove what was just installed]: the uninstaller Setup has just put in place does it, silently,
  and its own result is shown. No AI app was touched before the choice, so nothing is left. }
procedure RemoveChosen;
var
  Params, ResultFile, UnLogFile: String;
  Said, UnLog: AnsiString;
  Code, Waited: Integer;
  Started: Boolean;
begin
  PendingChoice := False;
  ResultFile := ExpandConstant('{tmp}\remove-result.txt');
  UnLogFile := ExpandConstant('{tmp}\remove-log.txt');
  Params := '/VERYSILENT /SUPPRESSMSGBOXES /NORESTART /RESULT="' + ResultFile + '" /LOG="' + UnLogFile + '"';
#ifdef TestBuild
  if Switch('ALLOWELEVATEDFORTEST', '') = 'yes' then Params := Params + ' /ALLOWELEVATEDFORTEST=yes';
#endif
  Said := '';
  Started := Exec(ExpandConstant('{app}\unins000.exe'), Params, '', SW_HIDE, ewWaitUntilTerminated, Code);
  { unins000.exe copies itself to a temporary folder, starts the copy and ends at once, so that
    the copy can delete unins000.exe. Waiting for the program that was started is therefore not
    waiting for the removal (CI runs 48794127257 and 48796565463: it "ended" in a quarter of a
    second, with nothing removed yet). The removal is finished when its result file is there:
    the uninstaller writes it last. Two minutes at most. }
  Waited := 0;
  while Started and (Waited < 480) and not (LoadStringFromFile(ResultFile, Said) and (Length(Said) > 0)) do begin
    Sleep(250);
    Waited := Waited + 1;
  end;
  if Started then Sleep(1000); { the copy closes its log and ends }
  if Started and StartsWith(String(Said), 'REMOVED') then
    ResultText := 'REMOVED WHAT WAS JUST INSTALLED' + NL + NL +
      'Windows asked for an administrator and the answer was No, and you chose to remove what had been unpacked. No AI app was changed. This PC is as it was before you started.' + NL + NL +
      'The uninstaller reported:' + NL + String(Said)
  else if Started and StartsWith(String(Said), 'NOT ALL REMOVED') then
    { the uninstaller ran to its end and removed itself, and something could not be removed
      (Phase 14): "use Installed apps, Uninstall", as below, could not be followed }
    ResultText := 'NOT FINISHED' + NL + NL +
      'What was just installed was removed, except what the uninstaller lists below. The uninstaller itself is gone: what to do is under each line.' + NL + NL + String(Said)
  else
    ResultText := 'NOT FINISHED' + NL + NL +
      'What was just installed could not be removed from here (exit code ' + IntToStr(Code) + '). To remove it: Windows Settings, Apps, Installed apps, winperf-mcp, Uninstall.' + NL + String(Said);
  { the uninstaller's own log goes into Setup's log: when the removal did not work, it says why }
  UnLog := '';
  if LoadStringFromFile(UnLogFile, UnLog) then Log('--- the uninstaller''s log (exit code ' + IntToStr(Code) + ') ---' + NL + String(UnLog))
  else Log('--- the uninstaller wrote no log (exit code ' + IntToStr(Code) + ') ---');
  SaveResult(ResultText);
  if not WizardSilent then ShowResultButtons;
end;

#ifdef TestBuild
{ Test builds only (/LAYOUTCHECK=file): is every control on a page inside the page, is every
  text as high as its words need, and does no control lie over another? CI compiles the test
  installer at larger text sizes and runs this; a real display is checked by eye. }
function PageProblems(const Page: TWizardPage; const Name: String; var Count: Integer): String;
var
  I, J, H: Integer;
  A, B: TControl;
begin
  Result := '';
  for I := 0 to Page.Surface.ControlCount - 1 do begin
    A := Page.Surface.Controls[I];
    if not A.Visible then continue;
    Count := Count + 1;
    if (A.Left < 0) or (A.Top < 0) or (A.Left + A.Width > Page.SurfaceWidth) or (A.Top + A.Height > Page.SurfaceHeight) then
      Result := Result + Name + ': control ' + IntToStr(I) + ' runs off the page (' + IntToStr(A.Left) + ',' + IntToStr(A.Top) + ' ' + IntToStr(A.Width) + 'x' + IntToStr(A.Height) + ' on ' + IntToStr(Page.SurfaceWidth) + 'x' + IntToStr(Page.SurfaceHeight) + ')' + NL;
    if A is TNewStaticText then begin
      H := A.Height;
      TNewStaticText(A).AdjustHeight;
      if A.Height > H then Result := Result + Name + ': text ' + IntToStr(I) + ' is cut off (' + IntToStr(H) + ' high, needs ' + IntToStr(A.Height) + ')' + NL;
    end;
    for J := I + 1 to Page.Surface.ControlCount - 1 do begin
      B := Page.Surface.Controls[J];
      if B.Visible and (A.Left < B.Left + B.Width) and (B.Left < A.Left + A.Width) and (A.Top < B.Top + B.Height) and (B.Top < A.Top + A.Height) then
        Result := Result + Name + ': controls ' + IntToStr(I) + ' and ' + IntToStr(J) + ' overlap' + NL;
    end;
  end;
end;

{ How far down a page its lowest control reaches, for the report: "apps: 180 of 309". A page
  whose text is in a box that fills it always reads as full. }
function PageUse(const Page: TWizardPage; const Name: String): String;
var
  I, Low: Integer;
begin
  Low := 0;
  for I := 0 to Page.Surface.ControlCount - 1 do
    if Page.Surface.Controls[I].Visible and (Page.Surface.Controls[I].Top + Page.Surface.Controls[I].Height > Low) then
      Low := Page.Surface.Controls[I].Top + Page.Surface.Controls[I].Height;
  Result := Name + ' ' + IntToStr(Low);
end;

{ Is a choice's label whole? A radio button does not wrap or grow: a label wider than the
  button is cut off without a sign. The label's width is measured with a text of the same
  words and the same bold type, which sizes itself; 20 units are the button's circle and gap. }
function LabelProblems(const R: TNewRadioButton; const Name: String; var Wide: Integer): String;
var
  T: TNewStaticText;
begin
  Result := '';
  T := TNewStaticText.Create(PageChoice);
  T.Parent := PageChoice.Surface;
  T.Visible := False;
  T.WordWrap := False;
  T.Font.Style := R.Font.Style;
  T.AutoSize := True;
  T.Caption := R.Caption;
  Wide := T.Width + ScaleX(20);
  if T.Width = 0 then Result := Name + ': its label could not be measured' + NL
  else if Wide > R.Width then Result := Name + ': its label is cut off (' + IntToStr(Wide) + ' wide with the button, ' + IntToStr(R.Width) + ' there)' + NL;
  T.Free;
end;

function LayoutReport: String;
var
  Count, W1, W2: Integer;
  P: String;
begin
  Count := 0;
  P := PageProblems(PageWelcome, 'welcome', Count) + PageProblems(PageChoice, 'choice', Count) +
       PageProblems(PageService, 'service', Count) + PageProblems(PageApps, 'apps', Count) +
       PageProblems(PageChanges, 'changes', Count) + PageProblems(PageResult, 'result', Count);
  { the result page with the two choices showing }
  PendingChoice := True;
  ShowResultButtons;
  P := P + PageProblems(PageResult, 'result with a choice', Count);
  PendingChoice := False;
  ShowResultButtons;
  { screen 2: both choices' labels whole, in either layout. and in the second layout the box
    can be reached and scrolled with the keyboard (a text box that takes the focus does) }
  P := P + LabelProblems(RadioFront, 'choice, the first choice', W1) + LabelProblems(RadioService, 'choice, the second choice', W2);
  if ChoiceInBox and not ChoiceMemo.TabStop then P := P + 'choice: the box with both texts cannot be reached with the keyboard' + NL;
  if P = '' then Result := 'layout: ok (' + IntToStr(Count) + ' controls on 7 pages; page ' + IntToStr(PageApps.SurfaceWidth) + 'x' + IntToStr(PageApps.SurfaceHeight) + ')' + NL
  else Result := 'layout: PROBLEMS' + NL + P;
  { which of screen 2's two layouts this display got, and by how much }
  if ChoiceInBox then Result := Result + 'screen 2: both texts in one box that scrolls (under the choices they need ' + IntToStr(ChoiceNeeds) + ' of ' + IntToStr(PageChoice.SurfaceHeight) + ')' + NL
  else Result := Result + 'screen 2: each choice''s text under it (' + IntToStr(ChoiceNeeds) + ' of ' + IntToStr(PageChoice.SurfaceHeight) + ' used)' + NL;
  Result := Result + 'pages, lowest control of ' + IntToStr(PageApps.SurfaceHeight) + ': ' + PageUse(PageWelcome, 'welcome') + ', ' + PageUse(PageChoice, 'choice') + ', ' +
    PageUse(PageService, 'service') + ', ' + PageUse(PageApps, 'apps') + ', ' + PageUse(PageChanges, 'changes') + ', ' + PageUse(PageResult, 'result') + NL;
  Result := Result + 'screen 2: the labels need ' + IntToStr(W1) + ' and ' + IntToStr(W2) + ' of ' + IntToStr(RadioFront.Width) + ' wide' + NL;
end;
#endif

{ A silent install shows no screens: its choices come from the switches, read once. }
procedure EnsureSilentChoices;
begin
  if not WizardSilent or ChoicesRead then exit;
  ChoicesRead := True;
  ModeService := RadioService.Checked;
  ExtractTemporaryFile('winperf-mcp.exe');
  ReadClients(ExpandConstant('{tmp}\winperf-mcp.exe'));
  ShowClients;
  ReadChoices;
end;

{ What to say when the service was removed and the install then did not go on. }
function NotFinishedAfterRemoval(const Why: String): String;
var
  C: Integer;
begin
  Result := 'NOT FINISHED' + NL + NL +
    'The background service was removed. Then ' + Why + '.' + NL + NL +
    'THE STATE OF THIS PC NOW' + NL +
    '- The background service: removed.' + NL +
    '- The program for your AI assistant: not installed. (The uninstaller from the earlier install is still in ' + ExpandConstant('{localappdata}\Programs\winperf-mcp') + '.)' + NL;
  for C := 0 to 1 do
    if (Clients[C].Kind = CK_MOVE) or (Clients[C].Kind = CK_DONE) then
      Result := Result + '- ' + Clients[C].Shown + ': its entry was not moved. It still points at the removed program and will not work.' + NL;
  if RenamedLeftover <> '' then Result := Result + NL + LeftoverText;
  Result := Result + NL + 'WHAT TO DO: run this installer again.' + NL;
end;

{ Before anything is unpacked. Going back from the service to "AI assistant only" starts here:
  the installed copy in Program Files removes the service, through one Windows prompt. If the
  answer is No, or the service is still there afterwards, the text returned stops Setup and
  nothing has been changed. }
function PrepareToInstall(var NeedsRestart: Boolean): String;
var
  Params: String;
  Code, C: Integer;
begin
  Result := '';
  EnsureSilentChoices;
#ifdef TestBuild
  if ExpandConstant('{param:LAYOUTCHECK|}') <> '' then begin
    SaveStringToFile(ExpandConstant('{param:LAYOUTCHECK|}'), LayoutReport, False);
    Result := 'Layout check only: nothing was installed.';
    Reported := True;
    exit;
  end;
#endif
  for C := 0 to 1 do Clients[C].Asked := Clients[C].Box.Checked;
  Log('--- what will change ---' + NL + ChangesText);
  if (CurrentPlace <> 2) or ModeService then exit;

  Params := '--uninstall-service';
  if not WizardSilent then Params := Params + ' --wait-on-error';
  Code := 0;
  if not ShellExec('runas', ServiceExe, Params, '', SW_SHOWNORMAL, ewWaitUntilTerminated, Code) then
    Result := 'The background service was not removed: Windows asked for an administrator and the answer was No (Windows error ' + IntToStr(Code) + '). Nothing was changed on this PC.'
  else if (Code <> 0) and ServiceInstalled then
    Result := 'The background service could not be removed (exit code ' + IntToStr(Code) + '; its own window showed why). Nothing else was changed on this PC. Run this installer again when that is solved, or use Uninstall.'
  else begin
    ServiceRemoved := True;
    RemovalLeftFile := Code <> 0;
  end;
  Log('removing the service first: code ' + IntToStr(Code) + ', removed ' + YesNo(ServiceRemoved));
#ifdef TestBuild
  { a test's injected failure: the service is gone and the install does not go on }
  if ServiceRemoved and (Switch('TESTFAIL', '') = 'afterremoval') then
    Result := NotFinishedAfterRemoval('the program could not be unpacked (a failure injected by a test)');
#endif
  if Result <> '' then begin
    Reported := True;
    SaveResult(Result);
  end;
end;

procedure CurStepChanged(CurStep: TSetupStep);
begin
#ifdef TestBuild
  { a test's injected failure (/TESTFAIL=unpack-afterremoval): the service was removed, Setup
    went on, and the unpack never happens. Abort at this step makes Setup end and shows
    nothing itself (Inno Setup's help, "Abort"), so what DeinitializeSetup below says is the
    only thing said. It stands for a real unpack failure only as far as our own text goes:
    on a real file error Inno Setup shows its own error box first, unless /SUPPRESSMSGBOXES. }
  if (CurStep = ssInstall) and ServiceRemoved and (Switch('TESTFAIL', '') = 'unpack-afterremoval') then begin
    Log('a test''s injected failure: the unpack is stopped after the service was removed');
    Abort;
  end;
#endif
  if CurStep = ssPostInstall then DoInstall;
end;

{ The exit code of a silent run that Setup itself would end with 0 (Phase 14; the owner and the
  design reviewer, 2026-12-12). Inno Setup calls GetCustomSetupExitCode only when Setup ran to
  completion and its exit code would have been 0 (its help, "Event Functions"). Before this, a
  silent install whose result began NOT FINISHED ended with 0, and a script reading the code
  took it for a good install.

  The rule is written so that nothing is 0 by accident: 0 only when the first line of the
  result is on the list of finished results below, and 20 for every other first line. A result
  added later is 20 until someone puts it on the list. The test installer_results
  (tests\installer_results.cmake) reads this file and fails when a first line Setup can write
  is on neither its finished list nor its not-finished list.

  In a run with windows the function returns 0, as before: a person reads the screen, and
  what Windows does with a non-zero code from an installer a person clicked through has not
  been checked. Where Setup chooses its own code (1 refused as administrator, 7 stopped before
  the unpack, 3 or more when the unpack fails) this function is not called. }
function FirstLineOf(const S: String): String;
var
  P: Integer;
begin
  P := Pos(#13, S);
  if P = 0 then Result := S else Result := Copy(S, 1, P - 1);
end;

function FinishedFirstLine(const First: String): Boolean;
begin
  Result :=
    (First = 'INSTALLED') or
    (First = 'INSTALLED - NO AI APP WAS SET UP') or
    (First = 'INSTALLED - ONE APP''S ENTRY WAS LEFT AS IT IS') or
    (First = 'INSTALLED - RESTART WINDOWS ONCE');
end;

function GetCustomSetupExitCode: Integer;
var
  First: String;
begin
  First := FirstLineOf(LastSavedResult);
  if not WizardSilent then Result := 0
  else if FinishedFirstLine(First) then Result := 0
  else Result := 20;
  Log('GetCustomSetupExitCode was called (a silent run: ' + YesNo(WizardSilent) + '). The result begins "' + First + '". It returns ' + IntToStr(Result) + '.');
end;

{ Setup is ending. If the service was removed and the program was then not unpacked (a file in
  use, a full disk, a cancel), nothing above has said so yet. }
procedure DeinitializeSetup();
var
  T: String;
begin
  if ServiceRemoved and not InstallDone and not Reported then begin
    T := NotFinishedAfterRemoval('the program could not be unpacked');
    SaveResult(T);
    if not WizardSilent then SuppressibleMsgBox(T, mbError, MB_OK, IDOK);
  end;
end;
