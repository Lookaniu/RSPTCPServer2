#ifndef APPLICATION_H
#define APPLICATION_H

class Application
{
public:
  Application(int argc, char **argv);
  int run() const;

private:
  int argc_;
  char **argv_;
};

#endif
