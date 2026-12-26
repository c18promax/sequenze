#import <AVFoundation/AVFoundation.h>
#import <Foundation/Foundation.h>
#import <Speech/Speech.h>
#include "AppleSpeech.h"
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>

#if ! __has_feature(objc_arc)
 #error "AppleSpeech.mm needs -fobjc-arc"
#endif

struct AppleSpeech::Impl
{
    SFSpeechRecognizer* recognizer = nil;
    NSOperationQueue* queue = nil;
};

AppleSpeech::AppleSpeech() : impl (new Impl())
{
    impl->recognizer = [[SFSpeechRecognizer alloc] initWithLocale: [NSLocale localeWithLocaleIdentifier: @"it-IT"]];
    impl->queue = [[NSOperationQueue alloc] init];
    impl->recognizer.queue = impl->queue; // answers do not wait for the interface
}

AppleSpeech::~AppleSpeech() = default;
bool AppleSpeech::compiledIn() { return true; }

void AppleSpeech::askPermission (std::function<void()> done)
{
    [SFSpeechRecognizer requestAuthorization: ^(SFSpeechRecognizerAuthorizationStatus) { if (done) done(); }];
}

std::string AppleSpeech::problem() const
{
    if (impl->recognizer == nil)
        return "italiano non disponibile";
    if ([SFSpeechRecognizer authorizationStatus] != SFSpeechRecognizerAuthorizationStatusAuthorized)
        return "manca il permesso (Privacy, Riconoscimento vocale)";
    if (! impl->recognizer.supportsOnDeviceRecognition)
        return "scarica la dettatura in italiano";
    return {};
}

std::string AppleSpeech::transcribe (const std::vector<float>& audio, const std::vector<std::string>& expected)
{
    if (audio.empty() || ! problem().empty())
        return {};

    struct State { std::mutex m; std::condition_variable c; bool done = false; std::string text; };
    auto state = std::make_shared<State>();
    @autoreleasepool
    {
        AVAudioFormat* format = [[AVAudioFormat alloc] initWithCommonFormat: AVAudioPCMFormatFloat32 sampleRate: 16000.0 channels: 1 interleaved: NO];
        const auto frames = (AVAudioFrameCount) audio.size();
        AVAudioPCMBuffer* buffer = [[AVAudioPCMBuffer alloc] initWithPCMFormat: format frameCapacity: frames];
        buffer.frameLength = frames;
        std::memcpy (buffer.floatChannelData[0], audio.data(), audio.size() * sizeof (float));

        SFSpeechAudioBufferRecognitionRequest* request = [[SFSpeechAudioBufferRecognitionRequest alloc] init];
        request.shouldReportPartialResults = NO;
        request.requiresOnDeviceRecognition = YES;
        NSMutableArray<NSString*>* words = [NSMutableArray array];
        for (const auto& e : expected)
            if (NSString* s = [NSString stringWithUTF8String: e.c_str()]) [words addObject: s];
        request.contextualStrings = words;

        SFSpeechRecognitionTask* task = [impl->recognizer recognitionTaskWithRequest: request
                                                                       resultHandler: ^(SFSpeechRecognitionResult* result, NSError* error)
        {
            if (error == nil && (result == nil || ! result.isFinal))
                return;
            const std::lock_guard<std::mutex> l (state->m);
            if (state->done) return;
            if (result != nil)
                if (const char* t = result.bestTranscription.formattedString.UTF8String) state->text = t;
            state->done = true;
            state->c.notify_all();
        }];
        [request appendAudioPCMBuffer: buffer];
        [request endAudio];

        std::unique_lock<std::mutex> l (state->m);
        if (! state->c.wait_for (l, std::chrono::seconds (6), [&] { return state->done; }))
        {
            l.unlock();
            [task cancel];
            return {};
        }
        return state->text;
    }
}
