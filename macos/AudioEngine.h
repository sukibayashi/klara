#import <Foundation/Foundation.h>
#ifdef __cplusplus
#import <AudioToolbox/AudioToolbox.h>
#endif

NS_ASSUME_NONNULL_BEGIN

typedef struct {
    // 0 = DeepFilterNet3, 1 = RNNoise, 2 = voice without AI, 3 = stereo EQ only
    int mode;
    float strength, gate, room, gain;
    bool voice, headset;
    float color, space, warmth, deEsser, compression;
    int effect;
    float amount, scream;
    bool muted;
} KLSettings;

typedef struct {
    float input, output, speech;
    bool gateOpen, deep, sleeping;
    int phase, keysLeft;
    float spokenSeconds, gain, strength, gate, room;
    int64_t frames;
    double progress;
} KLStats;

@interface KLFilter : NSObject
@property(nonatomic, copy) NSString *kind;
@property(nonatomic) double frequency, gain, quality;
@end

@interface KLAnalysis : NSObject
- (instancetype)initWithText:(NSString *)text;
@property(nonatomic, readonly) double preamp;
@property(nonatomic, readonly) NSArray<KLFilter *> *filters;
@property(nonatomic, readonly) NSArray<NSNumber *> *response;
@end

@interface KLProcessor : NSObject
- (BOOL)prepare:(KLSettings)settings profile:(NSString *)profile error:(NSError **)error;
- (void)apply:(KLSettings)settings;
- (void)updateProfile:(NSString *)profile;
- (void)calibrate:(int)action;
- (KLStats)stats;
- (BOOL)render:(NSURL *)source to:(NSURL *)destination error:(NSError **)error;
- (void)cancel;
@end

@interface KLStream : NSObject
@property(nonatomic) int inputChannel; // 0 = mono mix, 1 = left, 2 = right
+ (NSDictionary<NSString *,NSString *> *)devices:(BOOL)inputs;
+ (NSString *)defaultDevice:(BOOL)input;
- (BOOL)start:(KLProcessor *)processor input:(NSString *)input output:(NSString *)output
    recording:(nullable NSURL *)recording error:(NSError **)error;
- (int)failure;
- (float)monitorPeak;
- (int)overruns;
- (int)stop;
@end

#ifdef __cplusplus
// All clients feed one 10 ms frame, either 480 mono or 480 interleaved stereo samples.
constexpr UInt32 blockFrames = 480;
AudioStreamBasicDescription klaraFormat(UInt32 channels);
OSStatus openWave(NSURL *url, ExtAudioFileRef _Nullable * _Nonnull result);
OSStatus writeWave(ExtAudioFileRef file, float *stereo, UInt32 frames, bool async);
BOOL audioError(NSError **error, NSString *message, OSStatus code);
@interface KLProcessor (AudioThread)
- (bool)stereoOnly;
- (bool)process:(const float *)input output:(float *)stereo;
@end
#endif

NS_ASSUME_NONNULL_END
