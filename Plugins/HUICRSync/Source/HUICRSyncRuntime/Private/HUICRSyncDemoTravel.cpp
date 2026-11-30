#include "HUICRSyncSubsystem.h"

#include "Engine/World.h"
#include "HUICRSyncCalibrationSaveGame.h"
#include "HUICRSyncConnectionSaveGame.h"
#include "HUICRSyncActor.h"
#include "HUICRSyncHMDManagerBase.h"
#include "HUICRSyncHMDPawn.h"
#include "HUICRSyncPCManagerBase.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/PackageName.h"
#include "Serialization/MemoryWriter.h"
#include "Sockets.h"

namespace HUICRDemoTravel
{
const TCHAR* Package(EHUICRDemoScene Scene, bool bPC)
{
	switch (Scene)
	{
	case EHUICRDemoScene::Showcase: return bPC ? TEXT("/HUICRSync/Maps/PC/Main_PC") : TEXT("/HUICRSync/Maps/HMD/Main_HMD");
	case EHUICRDemoScene::Assembly: return bPC ? TEXT("/HUICRSync/Maps/PC/Assembly_PC") : TEXT("/HUICRSync/Maps/HMD/Assembly_HMD");
	default: return TEXT("");
	}
}

bool IsDestination(EHUICRDemoScene Scene)
{
	return Scene == EHUICRDemoScene::Showcase || Scene == EHUICRDemoScene::Assembly;
}
}

EHUICRDemoScene UHUICRSyncSubsystem::GetCurrentDemoScene() const
{
	const UWorld* World = GetWorld();
	if (!World) { return EHUICRDemoScene::None; }
	const FString Path = UWorld::RemovePIEPrefix(World->GetOutermost()->GetName());
	for (EHUICRDemoScene Scene : {EHUICRDemoScene::Showcase, EHUICRDemoScene::Assembly})
	{
		if (Path == HUICRDemoTravel::Package(Scene, false) || Path == HUICRDemoTravel::Package(Scene, true)) { return Scene; }
	}
	return EHUICRDemoScene::None;
}

bool UHUICRSyncSubsystem::CanRequestDemoSceneChange() const
{
	return Role == EHUICRSyncRole::HMD && bConnectionState && bIsLocalHMDHost && bLocalSceneReady &&
		!bGameStopped && ActiveCalibrationCount == 0 && !bOpeningDemoScene && !bDemoTravelNeeded &&
		RequestedDemoScene == EHUICRDemoScene::None && TargetDemoScene != EHUICRDemoScene::None && GetCurrentDemoScene() == TargetDemoScene;
}

bool UHUICRSyncSubsystem::RequestDemoSceneChange(EHUICRDemoScene Destination)
{
	if (!CanRequestDemoSceneChange() || Destination == TargetDemoScene || !HUICRDemoTravel::IsDestination(Destination)) { return false; }
	const FHUICRSyncPeerRuntimeState* Peer = FindDefaultPeer();
	if (!Peer || !Peer->bSupportsDemoTravel) { return false; }
	RequestedDemoScene = Destination;
	LastDemoRequest = FPlatformTime::Seconds();
	DemoRequestDeadline = LastDemoRequest + 5;
	SendDemoControl(*Peer, EDemoControl::Request, Destination);
	return true;
}

bool UHUICRSyncSubsystem::IsPeerInDemoWorld(const FHUICRSyncPeerRuntimeState& Peer) const
{
	return !Peer.bSupportsDemoTravel || TargetDemoScene == EHUICRDemoScene::None ||
		(!bOpeningDemoScene && !bDemoTravelNeeded && Peer.LoadedDemoRevision == DemoRevision);
}

bool UHUICRSyncSubsystem::SendDemoControl(const FHUICRSyncPeerRuntimeState& Peer, EDemoControl Kind, EHUICRDemoScene Destination)
{
	if (!SenderSocket || !Peer.UDPAddr.IsValid() || !Peer.Info.bConnected || !Peer.RemoteSession.IsValid()) { return false; }
	TArray<uint8> Bytes;
	FMemoryWriter Writer(Bytes, true);
	WriteSessionHeader(Writer, Peer, false);
	uint32 Magic = DemoControlMagic;
	uint8 Type = static_cast<uint8>(Kind), Scene = static_cast<uint8>(Destination);
	Writer << Magic << Type << DemoRevision << Scene;
	int32 Sent = 0;
	return SenderSocket->SendTo(Bytes.GetData(), Bytes.Num(), Sent, *Peer.UDPAddr) && Sent == Bytes.Num();
}

void UHUICRSyncSubsystem::ReceiveDemoControl(FHUICRSyncPeerRuntimeState& Peer, FArchive& Reader)
{
	uint8 Type = 0, Scene = 0;
	int32 Revision = 0;
	Reader << Type << Revision << Scene;
	const EHUICRDemoScene Destination = static_cast<EHUICRDemoScene>(Scene);
	const EDemoControl Kind = static_cast<EDemoControl>(Type);
	if (Reader.IsError() || !Reader.AtEnd() || Revision < 0 || !Peer.Info.bConnected ||
		!HUICRDemoTravel::IsDestination(Destination) || GetCurrentDemoScene() == EHUICRDemoScene::None) { return; }

	if (Role == EHUICRSyncRole::HMD && Kind == EDemoControl::State && Peer.Info.PeerId == DefaultPeerId)
	{
		if (Revision < DemoRevision || (Revision == DemoRevision && TargetDemoScene != EHUICRDemoScene::None && Destination != TargetDemoScene)) { return; }
		Peer.bSupportsDemoTravel = true;
		if (Revision != DemoRevision || TargetDemoScene != Destination)
		{
			// Even a headset that missed both legs of a round trip needs a fresh snapshot.
			const bool bMissedWorld = TargetDemoScene != EHUICRDemoScene::None && Revision != DemoRevision;
			bDemoTravelNeeded = bMissedWorld || GetCurrentDemoScene() != Destination;
			TargetDemoScene = Destination;
			DemoRevision = Revision;
			RequestedDemoScene = EHUICRDemoScene::None;
			if (bDemoTravelNeeded) { Peer.DemoTravelGraceUntil = FPlatformTime::Seconds() + 60; }
		}
		if (!bOpeningDemoScene && !bDemoTravelNeeded && CalibrationHMD.IsValid())
		{
			Peer.LoadedDemoRevision = DemoRevision;
			SendDemoControl(Peer, EDemoControl::Loaded, Destination);
		}
		return;
	}
	if (Role != EHUICRSyncRole::PC || !Peer.bSupportsDemoTravel || Revision != DemoRevision) { return; }
	if (Kind == EDemoControl::Loaded && TargetDemoScene == Destination)
	{
		if (Peer.LoadedDemoRevision != Revision)
		{
			Peer.LoadedDemoRevision = Revision;
			Peer.DemoTravelGraceUntil = 0;
			UE_LOG(LogTemp, Log, TEXT("HUICRSync demo participant %d loaded scene %d revision %d"), Peer.Info.ParticipantId, Scene, Revision);
			if (!bOpeningDemoScene && !bDemoTravelNeeded) { PublishCalibrationStatus(); }
		}
		return;
	}
	if (Kind != EDemoControl::Request || !IsPeerInDemoWorld(Peer) || !HostParticipantId ||
		Peer.Info.ParticipantId != HostParticipantId || !Peer.bHasCalibrated || bGameStopped || !CalibrationTurns.IsEmpty() ||
		Peer.ReadySceneGeneration <= 0 || TargetDemoScene != GetCurrentDemoScene() || Destination == TargetDemoScene) { return; }
	for (const auto& Pair : Peers)
	{
		if (Pair.Value.Info.bConnected && !Pair.Value.bSupportsDemoTravel)
		{
			UE_LOG(LogTemp, Warning, TEXT("HUICRSync demo travel requires a matching demo build on participant %d"), Pair.Value.Info.ParticipantId);
			return;
		}
	}
	if (!FPackageName::DoesPackageExist(HUICRDemoTravel::Package(Destination, true)))
	{
		UE_LOG(LogTemp, Error, TEXT("HUICRSync demo PC map is missing: %s"), HUICRDemoTravel::Package(Destination, true));
		return;
	}
	TargetDemoScene = Destination;
	++DemoRevision;
	bDemoTravelNeeded = true;
	NextDemoAnnouncement = 0;
	for (auto& Pair : Peers)
	{
		if (!Pair.Value.bSupportsDemoTravel || !Pair.Value.Info.bConnected) { continue; }
		Pair.Value.DemoTravelGraceUntil = FPlatformTime::Seconds() + 60;
		SendDemoControl(Pair.Value, EDemoControl::State, Destination);
	}
	UE_LOG(LogTemp, Log, TEXT("HUICRSync demo Host %d selected scene %d revision %d"), HostParticipantId, Scene, DemoRevision);
}

void UHUICRSyncSubsystem::ClearDemoWorldState()
{
	const bool bWasStopped = bGameStopped;
	bGameStopped = true;
	NotifyGameplayPauseIfChanged(bWasStopped);
	ClearSessionTraffic();
	ResetManagedSceneConnection();
	ResetLocalPawnPairing();
	LocalHMDPawn.Reset();
	LegacyPawnClass.Reset();
	ManagedSceneActors.Reset();
	LocalOnlySceneActors.Reset();
	LatestManagedActorStates.Reset();
	FieldActors.Reset();
	EarlyFieldRequests.Reset();
	PendingActorFieldEvents.Reset();
	bFieldReceivePending = false;
	SpawnedSyncActors.Reset();
	ActorIdCounters.Reset();
	PausedActorTicks.Reset();
	PausedPhysics.Reset();
	bCalibrationPaused = bHasStartedGame = bPendingHostCalibrationReady = bAwaitingFirstSpawn = false;
	bManagedScenePrepared = bInitialCalibrationSceneReady = false;
	const FHUICRSyncPeerRuntimeState* Host = FindCalibrationParticipant(HostParticipantId);
	bStartGameAfterCalibration = Host && Host->bHasCalibrated;
	for (auto& Pair : Peers)
	{
		auto& Peer = Pair.Value;
		DiscardManagedSceneTransfer(Peer);
		Peer.SceneGeneration = 0;
		Peer.PawnCounterpart.Reset();
		Peer.PawnRevision = 0;
		Peer.LastPawnSample = 0;
		Peer.PawnInstance = 0;
		Peer.Info.bHasHeadPose = false;
		// Handshakes are session-scoped and may be in flight for a newly arriving guest.
		for (auto It = Peer.PendingReliableCommands.CreateIterator(); It; ++It)
		{
			if (!It.Value().Address.EndsWith(TEXT("ConnectionRequest"))) { It.RemoveCurrent(); }
		}
	}
	CalibrationPC.Reset();
	CalibrationHMD.Reset();
}

void UHUICRSyncSubsystem::TickDemoTravel()
{
	UWorld* World = GetWorld();
	if (!World || !World->IsGameWorld() || !World->HasBegunPlay()) { return; }
	const bool bPC = Role == EHUICRSyncRole::PC;
	const double Now = FPlatformTime::Seconds();
	if (bPC && TargetDemoScene == EHUICRDemoScene::None) { TargetDemoScene = GetCurrentDemoScene(); }
	if (TargetDemoScene == EHUICRDemoScene::None) { return; }

	if (bDemoTravelNeeded && !bOpeningDemoScene)
	{
		const FName Map(HUICRDemoTravel::Package(TargetDemoScene, bPC));
		if (!FPackageName::DoesPackageExist(Map.ToString()))
		{
			UE_LOG(LogTemp, Error, TEXT("HUICRSync demo cannot load missing map %s"), *Map.ToString());
			StopSync();
			return;
		}
		bOpeningDemoScene = true;
		OpeningDemoScene = TargetDemoScene;
		bDemoTravelNeeded = false;
		ClearDemoWorldState();
		UE_LOG(LogTemp, Log, TEXT("HUICRSync demo opening %s revision %d"), *Map.ToString(), DemoRevision);
		UGameplayStatics::OpenLevel(World, Map);
		return;
	}
	if (bOpeningDemoScene)
	{
		const AActor* Manager = bPC ? static_cast<AActor*>(CalibrationPC.Get()) : static_cast<AActor*>(CalibrationHMD.Get());
		if (!Manager || Manager->GetWorld() != World || GetCurrentDemoScene() != OpeningDemoScene) { return; }
		bOpeningDemoScene = false;
		OpeningDemoScene = EHUICRDemoScene::None;
		if (bDemoTravelNeeded) { return; }
		UE_LOG(LogTemp, Log, TEXT("HUICRSync demo active %s revision %d"), *World->GetOutermost()->GetName(), DemoRevision);
		if (bPC)
		{
			BeginManagedGameplay();
			PublishCalibrationStatus();
		}
		else if (auto* PC = FindDefaultPeer())
		{
			PC->LoadedDemoRevision = DemoRevision;
			SendDemoControl(*PC, EDemoControl::Loaded, TargetDemoScene);
			CalibrationHMD->LoadCalibrationData();
		}
	}
	if (bPC && Now >= NextDemoAnnouncement)
	{
		NextDemoAnnouncement = Now + 0.4;
		for (auto& Pair : Peers)
		{
			auto& Peer = Pair.Value;
			if (Peer.bSupportsDemoTravel && Peer.Info.bConnected && Peer.LoadedDemoRevision != DemoRevision)
			{
				if (Peer.DemoTravelGraceUntil == 0) { Peer.DemoTravelGraceUntil = Now + 60; }
				SendDemoControl(Peer, EDemoControl::State, TargetDemoScene);
			}
		}
	}
	else if (!bPC && RequestedDemoScene != EHUICRDemoScene::None)
	{
		if (Now > DemoRequestDeadline || !bIsLocalHMDHost) { RequestedDemoScene = EHUICRDemoScene::None; }
		else if (Now - LastDemoRequest > 0.4)
		{
			LastDemoRequest = Now;
			if (auto* PC = FindDefaultPeer()) { SendDemoControl(*PC, EDemoControl::Request, RequestedDemoScene); }
		}
	}
}

void UHUICRSyncSubsystem::ResetDemoConnection()
{
	TargetDemoScene = RequestedDemoScene = OpeningDemoScene = EHUICRDemoScene::None;
	DemoRevision = 0;
	bDemoTravelNeeded = bOpeningDemoScene = false;
	NextDemoAnnouncement = DemoRequestDeadline = 0;
}

void UHUICRSyncSubsystem::PrepareDemoHMDManager(AHUICRSyncHMDManagerBase& Manager) const
{
	if (GetCurrentDemoScene() == EHUICRDemoScene::None) { return; }
	Manager.CalibrationSaveSlotName = TEXT("HUICRSync_Calibration");
	Manager.ConnectionSaveSlotName = TEXT("HUICRSync_PCConnection");
	auto Migrate = [](const TCHAR* OldSlot, const FString& Slot, int32 User, UClass* ExpectedType)
	{
		if (!UGameplayStatics::DoesSaveGameExist(Slot, User) && UGameplayStatics::DoesSaveGameExist(OldSlot, User))
		{
			if (USaveGame* Save = UGameplayStatics::LoadGameFromSlot(OldSlot, User); Save && Save->IsA(ExpectedType))
			{
				UGameplayStatics::SaveGameToSlot(Save, Slot, User);
			}
		}
	};
	Migrate(TEXT("Assembly_Calibration"), Manager.CalibrationSaveSlotName, Manager.CalibrationSaveUserIndex, UHUICRSyncCalibrationSaveGame::StaticClass());
	Migrate(TEXT("Assembly_PCConnection"), Manager.ConnectionSaveSlotName, Manager.ConnectionSaveUserIndex, UHUICRSyncConnectionSaveGame::StaticClass());
}
