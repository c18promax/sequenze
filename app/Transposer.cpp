#include "Transposer.h"
#include "Disk.h"
// (the two engines: TransposerRubberBand.cpp, TransposerFree.cpp)

Transposer::Transposer (Job j, Done onDone) : juce::Thread ("pbc-transpose"), job (std::move (j)), done (std::move (onDone)) {}

Transposer::~Transposer()
{
    stopThread (10000);
}

void Transposer::run()
{
    juce::StringArray outputs;
    int total = 0;
    for (auto& f : job.inputs)
        total += disk::Copies::get().available (f) ? 1 : 0;

    if (! job.outFolder.createDirectory())
    {
        if (done) done (false, "Impossibile creare la cartella " + job.outFolder.getFullPathName(), {});
        return;
    }

    int finished = 0;
    for (int i = 0; i < job.inputs.size(); ++i)
    {
        if (! disk::Copies::get().available (job.inputs[i]))
        {
            outputs.add ({});
            continue;
        }

        const auto out = job.outFolder.getChildFile (juce::File::createLegalFileName (job.outputNames[i]) + ".flac");
        juce::String error;
        const bool ok = transposeFile (job.inputs[i], out, job.semitones, job.formants[i],
                                       [this, finished, total] (float p)
                                       {
                                           progressValue = ((float) finished + p) / (float) juce::jmax (1, total);
                                           return ! threadShouldExit();
                                       },
                                       error);
        if (! ok)
        {
            job.outFolder.deleteRecursively();
            if (done && ! threadShouldExit()) // cancelled: the owner already knows (and may have started another one)
                done (false, "Errore: " + error, {});
            return;
        }
        outputs.add (out.getFullPathName());
        ++finished;
    }

    progressValue = 1.0f;
    if (done) done (true, juce::String (finished) + " tracce trasposte", outputs);
}
